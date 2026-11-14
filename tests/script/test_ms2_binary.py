"""Strict low-level MS2 encoding and explicit instrument-library failures."""
from pathlib import Path
import struct
import sys
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT/'py'))
import ms2_binary as b
from ms2_dump import iter_chunks


class MS2BinaryTests(unittest.TestCase):
    def test_opll_r3_feedback_and_waveforms_are_independent(self):
        for converter in (b.opll_patch_to_opl4, b.opll_patch_raw):
            for r3, expected in ((1, (0,0,2)), (8, (1,0,0)), (16, (0,1,0))):
                patch = bytes((0,0,0,r3,0,0,0,0))
                result = converter(patch)
                self.assertEqual((result[0xe0], result[0xe1], result[0xc0]), expected)

    def test_six_commands_are_rejected_not_spilled(self):
        with self.assertRaisesRegex(ValueError, 'five'):
            b._encode_channel_in_pattern([(0, [bytes((5, i)) for i in range(6)])])

    def test_bad_step_and_truncated_event_are_rejected(self):
        for sequence in ([(16, [b'\x01'])], [(0, [b'\x00'])]):
            with self.assertRaises(ValueError):
                b._encode_channel_in_pattern(sequence)

    def test_large_pattern_set_is_split_without_loss(self):
        pattern = [[(step, [bytes((4, 0)), bytes((0, 57)), bytes((5, 20)), bytes((1,))])
                    for step in range(16)] for channel in range(18)]
        data = b.MS2_SIGNATURE + b.build_patterns_chunks([pattern]*30, 30, 18) + b._sentinel_chunk()
        chunks = [c for c in iter_chunks(data) if c[1] == 6]
        self.assertGreater(len(chunks), 1)
        self.assertTrue(all(len(c[3]) <= 16384 for c in chunks))
        self.assertEqual(sum(int.from_bytes(c[3][:2], 'little') for c in chunks), 30)

    def test_standard_chunk_size_is_enforced(self):
        with self.assertRaises(ValueError):
            b._build_chunk(3, b'x'*16385)

    def test_library_does_not_fallback_on_missing_or_incomplete_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/'library.MS2'
            with self.assertRaises(FileNotFoundError):
                b._load_library_from_ms2(path)
            path.write_bytes(b.MS2_SIGNATURE + b._sentinel_chunk())
            with self.assertRaises(ValueError):
                b._load_library_from_ms2(path)

    def test_complete_generated_preset_library_roundtrips(self):
        instruments = b.build_2op_instruments_chunk_data([(b.OPLL_ROM_PATCHES[i], b.OPLL_PRESET_NAMES[i]) for i in range(1,16)])
        data = (b.MS2_SIGNATURE + b._build_chunk(2, b.build_tunings_chunk_data(1))
                + b._build_chunk(3, instruments) + b._sentinel_chunk())
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/'library.MS2'
            path.write_bytes(data)
            _, actual, count, presets = b._load_library_from_ms2(path)
            self.assertEqual(actual, instruments)
            self.assertEqual((count, presets), (1, 15))

    def test_committed_volume_calibration_not_staged_note_number_subtraction(self):
        self.assertEqual(b.opll_vol_to_ms2_vol(10, mode='db', ms2_note=57), 20)
        self.assertEqual(b.opll_vol_to_ms2_vol(10, mode='legacy'), 40)


if __name__ == '__main__':
    unittest.main()
