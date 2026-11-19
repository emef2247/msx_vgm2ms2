"""Standalone C exporter publication tests using authored, non-private VGM.

Build the CMake export_ms2 target first, or set MS2_C_EXECUTABLE to its absolute
path. Tests skip when that binary is absent; they never compile another runner.
For a build without zlib, set MS2_C_NO_ZLIB=1: compressed input must fail clearly,
while the target-option parity check still runs using uncompressed VGM.
Evidence is retained in outputs/ms2_c_cli_tests_* after each run.
"""
import csv
import gzip
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from test_ms2_c import ROOT, authored, reg, wait


def song_bytes():
    return authored(reg(0x30, 0x15) + reg(0x10, 0x80) + reg(0x20, 0x19)
                    + wait(900) + reg(0x30, 0x17) + wait(900)
                    + reg(0x20, 9) + wait(735))


def snapshot(folder):
    return {p.relative_to(folder).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in folder.rglob('*') if p.is_file()}


class CExportCLITests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        requested = os.environ.get('MS2_C_EXECUTABLE')
        executable = Path(requested) if requested else ROOT / 'build/c-release/export_ms2'
        if os.name == 'nt' and not executable.exists():
            executable = executable.with_suffix('.exe')
        cls.executable = executable.resolve()
        if not cls.executable.is_file():
            raise unittest.SkipTest('Build export_ms2 with CMake or set MS2_C_EXECUTABLE')
        (ROOT / 'outputs').mkdir(exist_ok=True)
        cls.evidence = Path(tempfile.mkdtemp(prefix='ms2_c_cli_tests_', dir=ROOT / 'outputs'))

    def setUp(self):
        self.folder = self.evidence / self._testMethodName
        self.folder.mkdir()
        self.serial = 0

    def source(self, relative='song.vgm', data=None):
        path = self.folder / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(song_bytes() if data is None else data)
        return path

    def run_cli(self, source, output, *options, success=None, env=None):
        self.serial += 1
        command = [str(self.executable), str(source)]
        if output is not None:
            command += ['--outdir', str(output)]
        command += options
        result = subprocess.run(command, capture_output=True, text=True, env=env, timeout=30)
        (self.folder / f'run{self.serial:02d}.log').write_text(
            repr(command) + '\n' + result.stdout + '\n' + result.stderr, encoding='utf-8')
        if success is True:
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        elif success is False:
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        return result

    def results(self, output):
        with (output / '_diagnostics_c/results.csv').open(newline='', encoding='utf-8') as stream:
            return list(csv.DictReader(stream))

    def test_recursive_mirroring_and_owned_force_are_deterministic(self):
        source = self.folder / 'input'
        self.source('input/alpha/song.vgm')
        self.source('input/beta/deep/song.vgm')
        self.source('input/tracks/original.vgm')
        output = self.folder / 'published'
        self.run_cli(source, output, success=True)
        for parent, stem in (('alpha', 'song'), ('beta/deep', 'song'), ('tracks', 'original')):
            self.assertTrue((output / parent / 'tracks' / f'{stem}.MS2').is_file())
            self.assertTrue((output / parent / '_diagnostics_c' / stem / f'{stem}.native.units.csv').is_file())
        rows = self.results(output)
        self.assertEqual([r['status'] for r in rows], ['ok', 'ok', 'ok'])
        self.assertEqual({r['ms2_path'] for r in rows},
                         {'alpha/tracks/song.MS2', 'beta/deep/tracks/song.MS2',
                          'tracks/tracks/original.MS2'})
        before = snapshot(output)
        self.run_cli(source, output, '--force', success=True)
        self.assertEqual(snapshot(output), before)
        single = self.source('default_file/song.vgm')
        self.run_cli(single, None, success=True)
        self.assertTrue((single.parent / 'tracks/song.MS2').is_file())
        default_root = self.folder / 'default_tree'
        self.source('default_tree/alpha/song.vgm')
        self.source('default_tree/beta/song.vgm')
        self.run_cli(default_root, None, success=True)
        for parent in ('alpha', 'beta'):
            self.assertTrue((default_root / parent / 'tracks/song.MS2').is_file())
            self.assertTrue((default_root / parent / '_diagnostics_c/song/song.native.units.csv').is_file())
        self.assertEqual([r['status'] for r in self.results(default_root)], ['ok', 'ok'])
        before = snapshot(default_root)
        self.run_cli(default_root, None, '--force', success=True)
        self.assertEqual(snapshot(default_root), before)

    def test_vgm_vgz_and_case_collisions_precede_publication(self):
        for index, other in enumerate(('song.vgz', 'SONG.VGZ')):
            with self.subTest(other=other):
                source = self.folder / str(index) / 'input'
                self.source(f'{index}/input/song.vgm')
                self.source(f'{index}/input/{other}', gzip.compress(song_bytes(), mtime=0))
                output = self.folder / str(index) / 'published'
                result = self.run_cli(source, output, '--force', success=False)
                self.assertIn('collision', (result.stdout + result.stderr).lower())
                self.assertEqual(snapshot(output), {})

    def test_force_preserves_edited_and_unowned_artifacts(self):
        targets = ('tracks/song.MS2', '_diagnostics_c/song/song.native.units.csv',
                   '_diagnostics_c/results.csv')
        marker = b'User-authored bytes must survive --force.\n'
        for owned in (False, True):
            for index, target in enumerate(targets):
                with self.subTest(owned=owned, target=target):
                    prefix = f'{"edited" if owned else "unowned"}_{index}'
                    source = self.source(f'{prefix}/song.vgm')
                    output = self.folder / prefix / 'published'
                    if owned:
                        self.run_cli(source, output, success=True)
                    artifact = output / target
                    artifact.parent.mkdir(parents=True, exist_ok=True)
                    artifact.write_bytes(marker)
                    self.run_cli(source, output, '--force', success=False)
                    self.assertEqual(artifact.read_bytes(), marker)
                    if target != '_diagnostics_c/results.csv':
                        rows = self.results(output)
                        self.assertEqual(rows[0]['status'], 'failed')
                        self.assertEqual(rows[0]['ms2_path'], '')

    def test_same_output_rejects_different_canonical_source(self):
        first = self.source('first/song.vgm')
        other = self.source('other/song.vgm')
        output = self.folder / 'published'
        self.run_cli(first, output, success=True)
        before = (output / 'tracks/song.MS2').read_bytes()
        result = self.run_cli(other, output, '--force', success=False)
        self.assertIn('another source', (result.stdout + result.stderr).lower())
        self.assertEqual((output / 'tracks/song.MS2').read_bytes(), before)
        self.assertEqual(self.results(output)[0]['ms2_path'], '')

    @unittest.skipIf(os.name == 'nt', 'POSIX symlink test; Windows reparse tests need privileges')
    def test_output_symlinks_cannot_escape_publication_root(self):
        source = self.source()
        for name in ('tracks', '_diagnostics_c'):
            with self.subTest(component=name):
                output = self.folder / name / 'published'
                outside = self.folder / name / 'outside'
                output.mkdir(parents=True)
                outside.mkdir()
                sentinel = outside / 'sentinel'
                sentinel.write_bytes(b'outside')
                (output / name).symlink_to(outside, target_is_directory=True)
                before = snapshot(outside)
                self.run_cli(source, output, '--force', success=False)
                self.assertEqual(snapshot(outside), before)

    def test_failures_keep_native_evidence_and_do_not_claim_stale_ms2(self):
        source = self.source()
        output = self.folder / 'published'
        self.run_cli(source, output, success=True)
        track = output / 'tracks/song.MS2'
        before = track.read_bytes()
        source.write_bytes(authored(reg(0x30, 0x15) + reg(0x10, 0x80)
                                    + reg(0x20, 0x19) + wait(65535)))
        self.run_cli(source, output, '--force', '--ticks-per-step', '0.00390625', success=False)
        self.assertEqual(track.read_bytes(), before)
        self.assertTrue((output / '_diagnostics_c/song/song.native.units.csv').is_file())
        row = self.results(output)[0]
        self.assertEqual((row['status'], row['ms2_path']), ('failed', ''))
        self.assertIn('capacity', row['error'].lower())
        source.write_bytes(authored(b'\x51'))
        self.run_cli(source, output, '--force', success=False)
        self.assertEqual(track.read_bytes(), before)
        row = self.results(output)[0]
        self.assertEqual((row['status'], row['ms2_path']), ('failed', ''))
        self.assertTrue(row['error'])

    def test_vgz_and_target_options_match_python_without_runtime_path(self):
        from native_source_music import build_native_performance
        from ms2_target import project_ms2
        import ms2_binary as binary

        source = self.source('song.vgz', gzip.compress(song_bytes(), mtime=0))
        if os.environ.get('MS2_C_NO_ZLIB') == '1':
            result = self.run_cli(source, self.folder / 'compressed_rejected', success=False)
            self.assertIn('zlib', (result.stdout + result.stderr).lower())
            self.assertFalse((self.folder / 'compressed_rejected/tracks/song.MS2').exists())
            source = self.source('song.vgm')
        library = self.folder / 'presets.MS2'
        instruments = binary.build_2op_instruments_chunk_data(
            [(binary.OPLL_ROM_PATCHES[i], binary.OPLL_PRESET_NAMES[i]) for i in range(1, 16)])
        library.write_bytes(binary.MS2_SIGNATURE + binary._build_chunk(3, instruments)
                            + binary._build_chunk(2, binary.build_tunings_chunk_data())
                            + binary._sentinel_chunk())
        native = build_native_performance(source, self.folder / 'python_native', source.stem)
        expected = project_ms2(native, stem='song', timer=1, video='pal', ticks_per_step=1.5,
                               base_ms2=library, force_stereo=True, vol_map='legacy')
        (self.folder / 'python_expected.MS2').write_bytes(expected.data)
        output = self.folder / 'published'
        env = os.environ.copy()
        if os.name != 'nt':
            env['PATH'] = '/nonexistent'
        self.run_cli(source, output, '--video', 'pal', '--timer', '1', '--ticks-per-step', '1.5',
                     '--vol-map', 'legacy', '--base-ms2', str(library), '--force-stereo',
                     success=True, env=env)
        self.assertEqual((output / 'tracks/song.MS2').read_bytes(), expected.data)


if __name__ == '__main__':
    unittest.main()
