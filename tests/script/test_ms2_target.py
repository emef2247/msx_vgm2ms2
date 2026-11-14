"""Authored MS2 projections verify musical events, not only successful encoding."""
from dataclasses import asdict, replace
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'py'), str(ROOT / 'tests/script'), str(ROOT / 'scripts')]
from native_music import NativeDevice, NativePerformance, NativeUnit, NativeVoice, NativePercussion, NativeControl
from ms2_target import project_ms2, MS2ProjectionError
from ms2_dump import iter_chunks
from test_native_imports import vgm
from export_ms2 import run_batch, _publish, _manifest


def performance(units=None, percussion=(), end=44100, devices=None, voices=None):
    devices = devices or (NativeDevice('opll:0', 'opll', 0, 3579545),)
    voices = voices or (NativeVoice('v1', 'opll:0', 'fm', (('instrument', 1), ('custom_patch', ()))),)
    if units is None:
        units = (NativeUnit('u1', 'opll:0', 'fm', 0, 0, end,
                            ((0, 440.0),), ((0, 0),), ((0, 'v1'),)),)
    return NativePerformance(devices, tuple(units), (), voices, tuple(percussion), (), end, 'authored', '')


def decoded_events(data):
    chunks = list(iter_chunks(data))
    settings = next(chunk[3] for chunk in chunks if chunk[1] == 1)
    n_channels = settings[71]
    result, base = [], 0
    lengths = {0: 1, 1: 0, 2: 1, 3: 1, 4: 1, 5: 1, 6: 1, 7: 1, 8: 1, 9: 2, 10: 1, 11: 1, 12: 1}
    for _, kind, _, payload in chunks:
        if kind != 6:
            continue
        count = int.from_bytes(payload[:2], 'little')
        pos = 2
        for pat in range(count):
            for channel in range(n_channels):
                at = 0
                while at < 16:
                    op = payload[pos]
                    pos += 1
                    if op & 128:
                        at += op & 127
                    else:
                        n = lengths[op]
                        value = int.from_bytes(payload[pos:pos+n], 'little') if n else None
                        pos += n
                        result.append((base + pat*16 + at, channel, op, value))
        if pos != len(payload):
            raise AssertionError('Unconsumed pattern bytes')
        base += 16 * count
    return result


class MS2TargetTests(unittest.TestCase):
    def test_direct_hz_pitch_and_source_is_immutable(self):
        source = performance()
        before = asdict(source)
        result = project_ms2(source, ticks_per_step=1)
        self.assertEqual(asdict(source), before)
        self.assertIn((0, 0, 0, 57), decoded_events(result.data))
        self.assertEqual(result.report['timing']['source_clock_hz'], 44100)
        self.assertTrue(result.report['timing']['target_step_samples_denominator'])
        self.assertEqual(decoded_events(result.data), [
            (e.target_step, e.target_channel, e.opcode, e.value) for e in result.events])

    def test_settings_use_literal_pattern_count_and_no_invented_song_loop(self):
        result = project_ms2(performance(end=4410))
        settings = next(chunk[3] for chunk in iter_chunks(result.data) if chunk[1] == 1)
        self.assertEqual(settings[65], result.report['patterns'])
        self.assertEqual(settings[66], 255)
        self.assertEqual(settings[70], 0)

    def test_internal_volume_and_pitch_do_not_retrigger(self):
        source = performance()
        unit = replace(source.units[0], pitch_curve=((0, 440.0), (22050, 880.0)),
                       volume_curve=((0, 0), (11025, 6), (22050, 10)))
        result = project_ms2(replace(source, units=(unit,)), ticks_per_step=1)
        notes = [e for e in result.events if e.opcode in (0, 2)]
        self.assertEqual([e.opcode for e in notes], [0, 2])
        self.assertEqual([e.value for e in notes], [57, 69])
        self.assertEqual(len([e for e in result.events if e.opcode == 5]), 3)

    def test_same_pitch_retrigger_has_off_before_on(self):
        source = performance(end=4410)
        first = replace(source.units[0], end_sample=2205)
        second = replace(first, unit_id='u2', start_sample=2205, end_sample=4410,
                         pitch_curve=((2205, 440.),), volume_curve=((2205, 0),), voice_curve=((2205, 'v1'),))
        result = project_ms2(replace(source, units=(first, second)), ticks_per_step=1)
        self.assertEqual(sum(e.opcode == 0 for e in result.events), 2)
        seam = [e.opcode for e in result.events if e.target_step == 3]
        self.assertEqual(seam, [1, 4, 0, 5])

    def test_final_off_on_pattern_boundary_is_retained(self):
        result = project_ms2(performance(end=11762), ticks_per_step=1)
        self.assertEqual(result.report['patterns'], 2)
        self.assertIn((16, 0, 1, None), decoded_events(result.data))

    def test_explicit_grid_capacity_fails_without_truncation(self):
        with self.assertRaisesRegex(MS2ProjectionError, 'pattern capacity'):
            project_ms2(performance(end=44100*100), ticks_per_step=1)
        automatic = project_ms2(performance(end=44100*100))
        self.assertLessEqual(automatic.report['patterns'], 255)

    def test_user_voice_changes_keep_gate_and_deduplicate_patch_bytes(self):
        source = performance()
        custom = NativeVoice('custom', 'opll:0', 'fm', (('instrument', 0), ('custom_patch', (1,2,3,4,5,6,7,8))))
        unit = replace(source.units[0], voice_curve=((0, 'v1'), (22050, 'custom')))
        result = project_ms2(replace(source, units=(unit,), voices=source.voices+(custom,)))
        self.assertEqual(result.report['instruments'], 16)
        self.assertEqual(sum(e.opcode == 0 for e in result.events), 1)
        self.assertEqual([e.value for e in result.events if e.opcode == 4], [0, 15])

    def test_all_five_rhythm_families_use_named_distinct_instruments(self):
        drums = tuple(NativePercussion(f'd{i}', 'opll:0', str(i), family, 0, 2205, ((0, 0),))
                      for i, family in enumerate(('BD','SD','TOM','CYM','HH')))
        result = project_ms2(performance(units=(), percussion=drums, end=4410), ticks_per_step=1)
        self.assertEqual(result.report['channels'], 5)
        self.assertEqual(len({e.value for e in result.events if e.opcode == 4}), 5)
        self.assertEqual(sum(e.opcode == 0 for e in result.events), 5)
        data = next(c[3] for c in iter_chunks(result.data) if c[1] == 3)
        instrument_names = [data[2+i*30+14:2+(i+1)*30].decode('ascii').strip()
                            for i in range(int.from_bytes(data[:2], 'little'))]
        for mapping in result.mappings:
            ch = mapping['target_channel']
            inst = next(e.value for e in result.events if e.target_channel == ch and e.opcode == 4)
            expected = {'BD':'BD1', 'SD':'SD1', 'TOM':'TOM1', 'CYM':'CYM', 'HH':'CLOSED HH'}
            self.assertEqual(instrument_names[inst], expected[mapping['source_channel']])

    def test_mixed_source_requires_reported_force_omission(self):
        source = performance()
        mixed = replace(source, devices=source.devices+(NativeDevice('psg:0','psg',0,1789773),),
                        controls=(NativeControl('c', 'psg:0', 'tone', 0, 0, 0, 'volume', ()),))
        with self.assertRaisesRegex(MS2ProjectionError, 'OPLL only'):
            project_ms2(mixed)
        result = project_ms2(mixed, force=True)
        self.assertEqual(result.report['omitted'][0]['source_chip'], 'psg')

    def test_unused_foreign_header_declaration_does_not_block_opll(self):
        source = performance()
        source = replace(source, devices=source.devices+(NativeDevice('psg:0','psg',0,1789773),))
        self.assertEqual(project_ms2(source).report['omitted'], [])

    def test_no_opll_does_not_produce_empty_success(self):
        source = performance(units=())
        with self.assertRaisesRegex(MS2ProjectionError, 'No OPLL'):
            project_ms2(source)

    def test_source_pattern_limit_and_channel_limit_are_separate(self):
        source = performance()
        lanes = tuple(replace(source.units[0], unit_id=f'u{i}', channel=i) for i in range(19))
        with self.assertRaisesRegex(MS2ProjectionError, 'channel capacity'):
            project_ms2(replace(source, units=lanes))

    def test_dump_has_source_samples_and_projected_steps(self):
        result = project_ms2(performance(end=4410))
        with tempfile.TemporaryDirectory() as folder:
            result.dump(folder, 'authored')
            csv = (Path(folder)/'authored.ms2.events.csv').read_text()
            self.assertIn('source_sample', csv)
            self.assertIn('target_step', csv)
            self.assertIn('shift_samples', csv)


class MS2BatchTests(unittest.TestCase):
    def make_source(self, path, psg=False):
        commands = bytes.fromhex('51 30 10 51 10 a0 51 20 18 62 62 51 20 08 62')
        if psg:
            commands += bytes.fromhex('a0 00 80 a0 01 01 a0 07 3e a0 08 0f 62')
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(vgm(commands, {0x10:3579545, 0x74:1789773} if psg else {0x10:3579545}))

    def test_failed_manifest_update_rolls_back_the_replaced_artifact(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder/'_diagnostics').mkdir()
            manifest = _manifest(folder)
            _publish(folder, 'tracks/a.MS2', b'old', manifest, False)
            with patch('export_ms2._write_manifest', side_effect=OSError('authored failure')):
                with self.assertRaises(OSError):
                    _publish(folder, 'tracks/a.MS2', b'new', manifest, True)
            self.assertEqual((folder/'tracks/a.MS2').read_bytes(), b'old')
            self.assertEqual(_manifest(folder)['files'], manifest['files'])
            self.assertFalse((folder/'_diagnostics/publication.json').exists())

    def test_product_owned_by_another_source_cannot_be_replaced(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder/'_diagnostics').mkdir()
            manifest = _manifest(folder)
            _publish(folder, 'blueprint/SONG.part01.mml', b'first', manifest, False, source='SONG.vgm')
            with self.assertRaisesRegex(ValueError, 'different'):
                _publish(folder, 'blueprint/SONG.part01.mml', b'second', manifest, True, source='SONG.part01.vgm')
            self.assertEqual((folder/'blueprint/SONG.part01.mml').read_bytes(), b'first')

    def test_similar_song_stems_do_not_delete_each_others_blueprints(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            self.make_source(folder/'in/SONG.vgm')
            self.make_source(folder/'in/SONG.partita.vgm')
            output = folder/'out'
            self.assertTrue(all(row['status']=='success' for row in run_batch(folder/'in', output)))
            self.assertEqual(run_batch(folder/'in/SONG.vgm', output, force=True)[0]['status'], 'success')
            self.assertTrue((output/'blueprint/SONG.partita.mml').exists())
            self.assertTrue((output/'tracks/SONG.partita.MS2').exists())

    def test_recursive_layout_and_force_rerun(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root/'input'/'provider'/'album'/'authored.vgm'
            self.make_source(source)
            output = root/'out'
            rows = run_batch(root/'input', output)
            self.assertEqual(rows[0]['status'], 'success', rows)
            package = output/'provider'/'album'
            self.assertTrue((package/'tracks/authored.MS2').exists())
            self.assertTrue((package/'tracks/authored.vgm').exists())
            self.assertTrue((package/'blueprint/authored.mml').exists())
            self.assertTrue((package/'blueprint/authored.midi').exists())
            self.assertEqual(run_batch(root/'input', output, force=True)[0]['status'], 'success')

    def test_reference_and_blueprint_survive_target_failure(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root/'authored.vgm'
            self.make_source(source, psg=True)
            rows = run_batch(source, root/'out')
            self.assertEqual(rows[0]['status'], 'conversion_failed')
            self.assertTrue(rows[0]['reference_vgm'])
            self.assertTrue(rows[0]['blueprint'])
            self.assertFalse((root/'out/tracks/authored.MS2').exists())

    def test_explicit_output_equal_to_input_directory_keeps_original_inputs(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            self.make_source(root/'authored.vgm')
            rows = run_batch(root, root)
            self.assertEqual(len(rows), 1)
            self.assertEqual(rows[0]['status'], 'success')
            self.assertEqual(len(run_batch(root, root, force=True)), 1)

    def test_beside_source_rerun_does_not_import_generated_references(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            self.make_source(root/'album/authored.vgm')
            self.assertEqual(len(run_batch(root)), 1)
            self.assertEqual(len(run_batch(root, force=True)), 1)
            self.assertFalse((root/'album/tracks/tracks').exists())

    def test_owned_ms2_is_removed_when_forced_new_projection_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root/'authored.vgm'
            self.make_source(source)
            output = root/'out'
            self.assertEqual(run_batch(source, output)[0]['status'], 'success')
            self.make_source(source, psg=True)
            # --force normally permits non-OPLL omission; force an explicit capacity error instead.
            row = run_batch(source, output, force=True, ticks_per_step=0.00001)[0]
            self.assertEqual(row['status'], 'conversion_failed')
            self.assertFalse((output/'tracks/authored.MS2').exists())
            self.assertTrue((output/'tracks/authored.vgm').exists())

    def test_authored_blueprint_is_not_overwritten_by_force(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root/'authored.vgm'
            self.make_source(source)
            output = root/'out'
            self.assertEqual(run_batch(source, output)[0]['status'], 'success')
            blueprint = output/'blueprint/authored.mml'
            blueprint.write_text('; user arrangement\n')
            row = run_batch(source, output, force=True)[0]
            self.assertEqual(row['status'], 'success')
            self.assertEqual(blueprint.read_text(), '; user arrangement\n')
            products = json.loads((output/'_diagnostics/authored/authored.products.json').read_text())
            self.assertTrue(any(p['product']=='blueprint' and p['status']=='failed' for p in products))


if __name__ == '__main__':
    unittest.main()
