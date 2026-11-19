#!/usr/bin/env python3
"""Development-only generator; building/running the C converter needs no Python."""
import argparse
import hashlib
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'py'))
import ms2_binary as binary


def generate():
    presets = [binary._build_2op_instrument(
        binary.opll_patch_to_opl4(binary.OPLL_ROM_PATCHES[i]),
        name=binary.OPLL_PRESET_NAMES[i]) for i in range(1, 16)]
    drums = []
    for name in ('BD1', 'SD1', 'TOM1', 'CYM', 'CLOSED HH'):
        _, text, tuning, registers = next(v for v in binary.MS2_RHYTHM_INSTRUMENTS if v[1].strip() == name)
        record = bytearray(30)
        record[0] = tuning
        record[3:14] = registers
        record[14:30] = text.encode().ljust(16, b' ')[:16]
        drums.append(record)
    digest = hashlib.sha256((ROOT / 'py/ms2_binary.py').read_bytes()).hexdigest()
    lines = ['/* Target records derived from existing py/ms2_binary.py; no new calibration.',
             ' * Source SHA256: ' + digest + ' */', '#ifndef MS2_PRESETS_H',
             '#define MS2_PRESETS_H', '#include <stdint.h>']
    for name, records in (('mc_presets', presets), ('mc_drums', drums)):
        lines.append(f'static const uint8_t {name}[{len(records)}][30] = {{')
        lines.extend('    {' + ','.join(str(v) for v in record) + '},' for record in records)
        lines.append('};')
    lines.append('#endif')
    return ('\n'.join(lines) + '\n').encode('utf-8')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    destination = ROOT / 'c/src/ms2_presets.h'
    expected = generate()
    if args.check:
        if destination.read_bytes() != expected:
            parser.exit(1, 'C target tables differ from their Python reference; inspect before regenerating.\n')
    else:
        destination.write_bytes(expected)
