"""Compare the independent C99 path at native, projected and binary boundaries."""
from collections import defaultdict
import csv
import gzip
import json
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'py'))
from native_source_music import build_native_performance
from native_registers import encode_control
from ms2_target import project_ms2, MS2ProjectionError
import ms2_binary as binary


def authored(commands, dual=False, clock=3579545):
    raw = bytearray(256)
    raw[:4] = b'Vgm '
    struct.pack_into('<I', raw, 8, 0x171)
    struct.pack_into('<I', raw, 0x10, clock | (0x40000000 if dual else 0))
    struct.pack_into('<I', raw, 0x34, 256 - 0x34)
    raw.extend(commands + b'\x66')
    struct.pack_into('<I', raw, 4, len(raw) - 4)
    return bytes(raw)


def reg(r, v, second=False):
    return bytes((0xa1 if second else 0x51, r, v))


def wait(n):
    return b'\x61' + struct.pack('<H', n)


def rows(path):
    with path.open(newline='', encoding='utf-8') as stream:
        return list(csv.DictReader(stream))


class CPortTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        existing = os.environ.get('MS2_C_RUNNER')
        compiler = shutil.which('cc')
        if compiler is None and not existing:
            raise unittest.SkipTest('C99 compiler unavailable; run the C tests in WSL')
        (ROOT / 'outputs').mkdir(exist_ok=True)
        cls.out = Path(tempfile.mkdtemp(prefix='ms2_c_differential_', dir=ROOT / 'outputs'))
        cls.serial = 0
        if existing:
            cls.runner = Path(existing).resolve()
            if not cls.runner.is_file():
                raise RuntimeError('MS2_C_RUNNER does not name an existing executable')
            return
        cls.runner = cls.out / 'fixture_runner'
        command = [compiler, '-std=c99', '-Wall', '-Wextra', '-Werror', '-O2',
                   '-DMS2_HAVE_ZLIB', '-I' + str(ROOT / 'c/include')]
        command += [str(ROOT / 'c/src' / name) for name in
                    ('native_music.c', 'ms2_binary.c', 'ms2_project.c', 'ms2_diagnostics.c')]
        command += [str(ROOT / 'c/tests/fixture_runner.c'), '-lm', '-lz', '-o', str(cls.runner)]
        result = subprocess.run(command, capture_output=True, text=True)
        (cls.out / 'compile.log').write_text(result.stdout + result.stderr, encoding='utf-8')
        if result.returncode:
            raise RuntimeError('C build failed: ' + result.stderr)
        cls.serial = 0

    @classmethod
    def tearDownClass(cls):
        print('Retained C/Python evidence:', cls.out)

    def compare(self, source, ticks=None, pal=False, library=None):
        type(self).serial += 1
        folder = self.out / f'{self.serial:03d}_{source.stem}'
        folder.mkdir()
        native = build_native_performance(source, folder / 'python', source.stem)
        options = dict(force=True)
        if ticks is not None:
            options['ticks_per_step'] = float(ticks)
        if pal:
            options['video'] = 'pal'
        if library:
            options['base_ms2'] = library
        expected = project_ms2(native, stem=source.stem, **options)
        expected.dump(folder / 'python', source.stem)
        (folder / 'python.MS2').write_bytes(expected.data)
        command = [str(self.runner), str(source), str(folder / 'c.MS2'), str(folder),
                   source.stem, str(ticks) if ticks is not None else 'auto', 'pal' if pal else 'ntsc']
        if library:
            command.append(str(library))
        result = subprocess.run(command, capture_output=True, text=True)
        (folder / 'run.log').write_text(result.stdout + result.stderr, encoding='utf-8')
        self.assertEqual(result.returncode, 0, f'{source}: {result.stderr}')
        self.compare_native(native, folder, source.stem)
        observed = rows(folder / f'{source.stem}.ms2.events.csv')
        fields = ('source_id', 'device_id', 'source_channel', 'source_sample',
                  'target_channel', 'target_step', 'opcode', 'value', 'reason')
        py_events = rows(folder / 'python' / f'{source.stem}.ms2.events.csv')
        self.assertEqual([[row[f] for f in fields] for row in observed],
                         [[row[f] for f in fields] for row in py_events])
        self.assertEqual((folder / 'c.MS2').read_bytes(), expected.data, str(source))
        return folder

    def compare_native(self, native, folder, stem):
        voice_rows = rows(folder / f'{stem}.native.voices.csv')
        voices = {}
        for row in voice_rows:
            inst = int(row['instrument'])
            patch = tuple(None if int(row[f'patch{i}']) < 0 else int(row[f'patch{i}']) for i in range(8))
            voices[int(row['voice_index'])] = (None if inst < 0 else inst, patch if inst <= 0 else ())
        expected_voices = {}
        for voice in native.voices:
            if voice.section == 'fm' and voice.device_id.startswith('opll:'):
                p = dict(voice.parameters)
                expected_voices[voice.voice_id] = (p['instrument'], tuple(p['custom_patch']))
        grouped = defaultdict(list)
        for row in rows(folder / f'{stem}.native.units.csv'):
            identity = f"opll:{row['instance']}:fm:{row['channel']}:gate:{row['gate_index']}"
            grouped[identity].append(row)
        expected_units = {u.unit_id: u for u in native.units if u.device_id.startswith('opll:') and u.section == 'fm'}
        self.assertEqual(set(grouped), set(expected_units))
        def collapse(values):
            result = []
            for sample, value in values:
                if not result or result[-1][1] != value:
                    result.append((sample, value))
            return result
        for identity, records in grouped.items():
            unit = expected_units[identity]
            self.assertEqual((int(records[0]['start_sample']), int(records[0]['end_sample'])),
                             (unit.start_sample, unit.end_sample))
            pitch = collapse([(int(row['sample']), None if row['pitch_hz'] == 'unknown' else float(row['pitch_hz'])) for row in records])
            self.assertEqual(len(pitch), len(unit.pitch_curve))
            for (at, value), (want_at, want_value) in zip(pitch, unit.pitch_curve):
                self.assertEqual(at, want_at)
                if value is None or want_value is None:
                    self.assertIs(value, want_value)
                else:
                    self.assertEqual(value, want_value)
            level = collapse([(int(row['sample']), None if int(row['volume']) < 0 else int(row['volume'])) for row in records])
            self.assertEqual(level, list(unit.volume_curve))
            voice = collapse([(int(row['sample']), voices[int(row['voice_index'])]) for row in records])
            self.assertEqual(voice, [(at, expected_voices[v]) for at, v in unit.voice_curve])
        devices = {d.device_id: d for d in native.devices}
        controls = []
        for c in native.controls:
            if devices[c.device_id].chip == 'opll':
                controls.append((c.sample, c.order, devices[c.device_id].instance,
                                 dict(c.parameters)['register'], encode_control(c, devices[c.device_id])[2]))
        c_controls = [(int(r['sample']), int(r['order']), int(r['instance']), int(r['reg']), int(r['value']))
                      for r in rows(folder / f'{stem}.native.writes.csv')]
        self.assertEqual(c_controls, controls)
        percussion = defaultdict(list)
        for row in rows(folder / f'{stem}.native.percussion.csv'):
            percussion[row['event_id']].append(row)
        expected_drums = {e.event_id: e for e in native.percussion if e.device_id.startswith('opll:')}
        self.assertEqual(set(percussion), set(expected_drums))
        for identity, records in percussion.items():
            e = expected_drums[identity]
            self.assertEqual(records[0]['family'], e.instrument_family)
            self.assertEqual(int(records[0]['start_sample']), e.start_sample)
            self.assertEqual(None if records[0]['stop_sample'] == 'unknown' else int(records[0]['stop_sample']), e.stop_sample)
            self.assertEqual([(int(r['sample']), None if int(r['volume']) < 0 else int(r['volume'])) for r in records], list(e.volume_curve))

    def test_public_opll_native_events_and_bytes(self):
        sources = sorted((ROOT / 'tests/fixtures/public/opll').rglob('*.vgm'))
        self.assertGreaterEqual(len(sources), 19)
        for source in sources:
            with self.subTest(source=source.relative_to(ROOT)):
                self.compare(source)

    def test_same_sample_unknown_custom_retrigger_dual_and_gzip(self):
        command = (reg(0x20, 0x19) + reg(0x10, 0x80) + reg(0x30, 0)
                   + reg(0, 0x21) + wait(900) + reg(0x20, 9) + reg(0x20, 0x19)
                   + reg(0x10, 0xa0) + reg(0x30, 0x23) + wait(900)
                   + reg(0x30, 0x11, True) + reg(0x10, 0x80, True)
                   + reg(0x20, 0x19, True) + wait(900) + reg(14, 0x31)
                   + reg(0x37, 0x52) + reg(0x38, 0x47) + wait(300) + reg(14, 0x20))
        source = self.out / 'authored.vgm'
        source.write_bytes(authored(command, dual=True))
        self.compare(source, ticks='1')
        compressed = source.with_suffix('.vgz')
        compressed.write_bytes(gzip.compress(source.read_bytes()))
        if os.environ.get('MS2_C_NO_ZLIB') == '1':
            self.compare(source, ticks='1.5', pal=True)
            run = subprocess.run([str(self.runner), str(compressed), str(self.out / 'compressed.MS2'),
                                  str(self.out), 'compressed'], capture_output=True)
            self.assertNotEqual(run.returncode, 0)
            self.assertIn(b'zlib', run.stderr.lower())
        else:
            self.compare(compressed, ticks='1.5', pal=True)

    def test_base_library_order_and_discarded_invalid_tuning(self):
        instruments = binary.build_2op_instruments_chunk_data(
            [(binary.OPLL_ROM_PATCHES[i], binary.OPLL_PRESET_NAMES[i]) for i in range(1, 16)])
        library = self.out / 'library.MS2'
        library.write_bytes(binary.MS2_SIGNATURE + binary._build_chunk(3, instruments)
                            + binary._build_chunk(2, binary.build_tunings_chunk_data(1)) + binary._sentinel_chunk())
        source = self.out / 'library_song.vgm'
        source.write_bytes(authored(reg(0x30, 0x10) + reg(0x10, 0x80) + reg(0x20, 0x19) + wait(735)))
        self.compare(source, library=library)
        record = bytearray(instruments[2:32]); record[0] = 2
        invalid = struct.pack('<H', 16) + instruments[2:] + record
        library.write_bytes(binary.MS2_SIGNATURE + binary._build_chunk(3, invalid)
                            + binary._build_chunk(2, binary.build_tunings_chunk_data(1)) + binary._sentinel_chunk())
        run = subprocess.run([str(self.runner), str(source), str(self.out / 'bad.MS2'), str(self.out),
                              'bad', 'auto', 'ntsc', str(library)], capture_output=True, text=True)
        self.assertNotEqual(run.returncode, 0)
        self.assertIn('tuning', run.stderr.lower())

    def test_malformed_and_target_capacity_fail_explicitly(self):
        source = self.out / 'invalid.vgm'
        for command in (b'\x51', b'\x67\x66\x00\xff\xff\xff\x7f', b'\x01', b'\x64\x60\x01\x00'):
            source.write_bytes(authored(command))
            run = subprocess.run([str(self.runner), str(source), str(self.out / 'invalid.MS2'), str(self.out), 'invalid'], capture_output=True)
            self.assertNotEqual(run.returncode, 0)
        source.write_bytes(authored(reg(0x30, 0x10) + reg(0x10, 0x80) + reg(0x20, 0x19) + wait(65535)))
        run = subprocess.run([str(self.runner), str(source), str(self.out / 'capacity.MS2'), str(self.out), 'capacity', '0.00390625'], capture_output=True)
        self.assertNotEqual(run.returncode, 0)
        self.assertIn(b'capacity', run.stderr.lower())


if __name__ == '__main__':
    unittest.main()
