"""MS2 binary packing ported from msx_vgm2ms2 at 83dae42.

Source analysis and frame/Segment interpretation deliberately do not live here.
The committed volume calibration is retained; the source staged experiment is not.
"""
import math
import struct
from pathlib import Path


MS2_SIGNATURE = bytes([0x4D, 0x53, 0xC2, 0xB2, 0x0D, 0x0A, 0x00, 0x1A])

OPLL_ROM_PATCHES: dict[int, bytes] = {
    1:  bytes([0x71, 0x61, 0x1e, 0x07, 0xd3, 0x01, 0x99, 0x00]),  # Violin
    2:  bytes([0x13, 0x41, 0x1a, 0x06, 0xd3, 0x83, 0x40, 0x00]),  # Guitar
    3:  bytes([0x11, 0x61, 0x0e, 0x08, 0xf5, 0x70, 0x00, 0x00]),  # Piano
    4:  bytes([0x32, 0x21, 0x1e, 0x06, 0xe1, 0x76, 0x01, 0x00]),  # Flute
    5:  bytes([0x21, 0x22, 0x16, 0x05, 0xf0, 0x71, 0x00, 0x00]),  # Clarinet
    6:  bytes([0x31, 0x23, 0x16, 0x06, 0xf0, 0x00, 0x00, 0x00]),  # Oboe
    7:  bytes([0x21, 0x61, 0x19, 0x07, 0xf6, 0x65, 0x00, 0x00]),  # Trumpet
    8:  bytes([0x22, 0x21, 0x14, 0x08, 0xff, 0xf8, 0x00, 0x00]),  # Organ
    9:  bytes([0x31, 0x22, 0x11, 0x06, 0xf0, 0x00, 0x00, 0x00]),  # Horn
    10: bytes([0x32, 0x21, 0x1e, 0x08, 0xe0, 0x00, 0x00, 0x00]),  # Synthesizer
    11: bytes([0x01, 0x61, 0x0f, 0x06, 0xe6, 0x65, 0x00, 0x00]),  # Harpsichord
    12: bytes([0x32, 0x21, 0x15, 0x00, 0xf6, 0xaa, 0x00, 0x00]),  # Vibraphone
    13: bytes([0x01, 0x02, 0x1d, 0x07, 0xf3, 0xf5, 0x00, 0x00]),  # Synth Bass
    14: bytes([0x21, 0x22, 0x08, 0x00, 0xf6, 0xf3, 0x00, 0x00]),  # Acoustic Bass
    15: bytes([0x21, 0x62, 0x1b, 0x07, 0xf5, 0xf6, 0x00, 0x00]),  # Electric Guitar
}

OPLL_PRESET_NAMES: dict[int, str] = {
    0:  'User Defined',
    1:  'Violin',
    2:  'Guitar',
    3:  'Piano',
    4:  'Flute',
    5:  'Clarinet',
    6:  'Oboe',
    7:  'Trumpet',
    8:  'Organ',
    9:  'Horn',
    10: 'Synthesizer',
    11: 'Harpsichord',
    12: 'Vibraphone',
    13: 'Synth Bass',
    14: 'Acoustic Bass',
    15: 'Electric Guitar',
}

MS2_TUNINIG = [
(0,'Equal Temp.',[0, 128, 256, 384, 512, 640, 768, 896, 1024, 1152, 1280, 1408]),
(1,'MB Amiga detune',[-3, 125, 255, 381, 514, 640, 768, 898, 1026, 1152, 1279, 1413]),
(2,'MB turboR detune',[0, 128, 256, 384, 511, 640, 767, 896, 1024, 1152, 1279, 1408]),
(3,'MB FM Editor T-3',[-46, 80, 212, 342, 470, 600, 732, 862, 990, 1120, 1250, 1380]),
(4,'MB FM Editor T-2',[-34, 92, 222, 352, 480, 610, 742, 870, 998, 1128, 1258, 1386]),
(5,'MB FM Editor T-1',[-20, 106, 236, 364, 490, 620, 752, 880, 1006, 1136, 1264, 1392]),
(6,'MB FM Editor T+0',[-8, 118, 246, 374, 500, 630, 760, 888, 1014, 1144, 1272, 1400]),
(7,'MB FM Editor T+1',[4, 130, 258, 384, 510, 640, 770, 896, 1022, 1152, 1280, 1406]),
(8,'MB FM Editor T+2',[16, 142, 268, 396, 522, 648, 778, 904, 1030, 1158, 1286, 1412]),
(9,'MB FM Editor T+3',[30, 154, 280, 406, 532, 658, 788, 912, 1038, 1166, 1294, 1420]),
(10,'MB FM Player T-3',[-40, 86, 218, 348, 476, 606, 738, 866, 994, 1124, 1254, 1382]),
(11,'MB FM Player T-2',[-28, 98, 228, 358, 486, 616, 746, 874, 1002, 1132, 1262, 1390]),
(12,'MB FM Player T-1',[-16, 110, 240, 368, 496, 624, 756, 884, 1010, 1140, 1268, 1396]),
(13,'MB FM Player T+0',[-2, 124, 252, 380, 506, 634, 764, 892, 1018, 1148, 1276, 1404]),
(14,'MB FM Player T+1',[10, 136, 264, 390, 516, 644, 774, 898, 1026, 1154, 1282, 1408]),
(15,'MB FM Player T+2',[24, 148, 274, 400, 526, 654, 782, 908, 1034, 1162, 1290, 1416]),
(16,'MB FM Player T+3',[36, 160, 286, 412, 536, 664, 792, 916, 1042, 1170, 1298, 1424]),
(17,'MB WAV detune -3',[-13, 104, 232, 362, 491, 620, 749, 878, 1007, 1136, 1266, 1394]),
(18,'MB WAV detune -2',[-9, 111, 240, 369, 498, 627, 756, 884, 1013, 1142, 1271, 1399]),
(19,'MB WAV detune -1',[-4, 120, 248, 377, 505, 633, 762, 890, 1018, 1147, 1276, 1403]),
(20,'MB WAV detune +1',[8, 136, 263, 391, 519, 646, 774, 902, 1029, 1157, 1285, 1412]),
(21,'MB WAV detune +2',[17, 144, 271, 399, 526, 653, 780, 907, 1034, 1162, 1290, 1417]),
(22,'MB WAV detune +3',[25, 152, 279, 406, 533, 659, 786, 913, 1040, 1167, 1295, 1422]),
]

MS2_RHYTHM_INSTRUMENTS = [
(15,'BD1             ',0,bytes([0x28,0x21,0x03,0x00,0xFB,0xF6,0xFF,0xFF,0x00,0x05,0x0E])),
(16,'SD1             ',0,bytes([0x06,0x02,0xC2,0x00,0x63,0xE8,0xE3,0xFC,0x03,0x06,0x0C])),
(17,'TOM1            ',0,bytes([0xD2,0x43,0x09,0x00,0x78,0xFF,0x3C,0x06,0x05,0x02,0x0C])),
(18,'CLOSED HH       ',0,bytes([0x3F,0xCF,0xC0,0x00,0xF1,0xD9,0x03,0xB8,0x02,0x00,0x0C])),
(19,'CYM             ',0,bytes([0x67,0x78,0x1A,0x0C,0xE8,0xF7,0xF5,0xFA,0x00,0x06,0x08])),
]

STEPS_PER_PATTERN = 16

MAX_PATTERN_CHUNK_SIZE = 16384

MS2_MAX_PATTERNS = 255

def opll_patch_to_opl4(patch_bytes: bytes) -> dict:
    """Convert YM2413 user-patch (R0..R7) to OPL4 2OP registers."""

    r = (bytes(patch_bytes)[:8] + bytes(max(0, 8 - len(patch_bytes))))[:8]

    # 20h: AM/VIB/EGT/KSR/MULT
    reg20 = r[0]      # M
    reg21 = r[1]      # C

    # 40h: KSL/TL
    reg40 = r[2]                  # M KL/TL
    reg41 = r[3] & 0xC0           # C KL only

    # 60h: AR/DR
    reg60 = r[4]                  # M
    reg61 = r[5]                  # C

    # 80h: SL/RR
    reg80 = r[6]                  # M
    reg81 = r[7]                  # C

    # E0/E1: DT1 (OPL4)
    reg_e0 = (r[3] >> 3) & 0x01  # OPLL DM waveform bit
    reg_e1 = (r[3] >> 4) & 0x01  # OPLL DC waveform bit

    # C0: FB (from OPLL R03 bits 2:0)
    reg_c0 = (r[3] & 0x07) << 1  # OPLL FB bits 2:0; OPL CNT=0

    return {
        0x20: reg20, 0x21: reg21,
        0x40: reg40, 0x41: reg41,
        0x60: reg60, 0x61: reg61,
        0x80: reg80, 0x81: reg81,
        0xE0: reg_e0, 0xE1: reg_e1,
        0xC0: reg_c0,
    }

def opll_patch_raw(patch_bytes: bytes) -> dict:
    """Pack YM2413 patch (R0..R7) into OPL4 2OP registers (direct mapping)."""

    r = (bytes(patch_bytes)[:8] + b'\x00' * max(0, 8 - len(patch_bytes)))[:8]

    return {
        0x20: r[0],          # M AM/VB/EG/KR/ML
        0x21: r[1],          # C AM/VB/EG/KR/ML

        0x40: r[2],          # M KL/TL
        0x41: r[3] & 0xC0,   # C KL only

        0x60: r[4],          # M AR/DR
        0x61: r[5],          # C AR/DR

        0x80: r[6],          # M SL/RR
        0x81: r[7],          # C SL/RR

        0xE0: (r[3] >> 3) & 0x01,   # OPLL DM waveform
        0xE1: (r[3] >> 4) & 0x01,   # OPLL DC waveform

        0xC0: (r[3] & 0x07) << 1,   # FB
    }

def loudness_comp_db(ms2_note: int) -> int:
    """Return the equal-loudness compensation offset for the given MS2 note (0..95).

    Applied only in 'db' vol-map mode as a post-processing step on the encoded
    MS2 volume value (0x05 domain).  Implements curve A:

    - low  band (ms2_note <  36, below C3,  < ~131 Hz): +2
    - mid  band (ms2_note < 72,  C3–B5, ~131–988 Hz):    0
    - high band (ms2_note >= 72, C6 and above, ≥ ~1047 Hz): +3
    """
    if ms2_note < 36:
        return 2   # low band
    if ms2_note < 72:
        return 0   # mid band
    return 3

def opll_vol_to_ms2_vol(
    opll_vol: int,
    mode: str = "legacy",
    ms2_note: int | None = None,
) -> int:
    """
    OPLL volume (0..15) -> MS2 TL (0..63)

    TL semantics:
      - smaller TL = louder
      - larger TL  = quieter
      - TL=63      = silence

    db mode design:
      - Base mapping is intentionally simple: TL = v * 2
      - v=15 is reserved as explicit silence (TL=63)
      - Note compensation 'comp' is SUBTRACTED so positive comp makes it louder
        (because TL decreases)
    """
    v = int(opll_vol)  # caller guarantees 0..15

    if mode == "db":
        # 1) Base TL from OPLL volume
        if v == 15:
            return 63  # explicit mute step (do not apply compensation)

        base_tl = v * 2

        # 2) Note-dependent loudness compensation
        comp = loudness_comp_db(ms2_note) if ms2_note is not None else 0

        # Positive comp => louder => TL down
        tl = base_tl - comp

        # 3) Clamp to TL domain
        if tl < 0:
            tl = 0
        elif tl > 63:
            tl = 63
        return tl

    # legacy: keep previous behavior
    tl = int(round(v * 4.0))
    if tl < 0:
        tl = 0
    elif tl > 63:
        tl = 63
    return tl

def _sentinel_chunk() -> bytes:
    return struct.pack('<BBH', 0, 0, 0)

def build_song_settings_data(
    description: str,
    n_patterns: int,
    n_tunings: int,
    n_channels: int,
    n_2op_inst: int,
    n_4op_inst: int = 1,
    n_wav_inst: int = 1,
    n_pitch_env: int = 1,
    timer: int = 0,
    timer_divider: int = 0x0C00,
    modulation_depth: int = 0,
    starting_instruments: list | None = None,
    channel_pan: list | None = None,
) -> bytes:
    if not 1 <= n_patterns <= 255 or not 1 <= n_channels <= 18:
        raise ValueError("MS2 pattern/channel count exceeds target bounds")
    data = bytearray(291)
    desc_b = description.encode('ascii', errors='replace')
    desc_b = (desc_b + b' ' * 65)[:65]
    data[0:65] = desc_b
    data[65] = n_patterns
    data[66] = 255
    data[67] = timer
    struct.pack_into('<H', data, 68, timer_divider)
    data[70] = modulation_depth
    data[71] = min(42, n_channels)
    data[72] = min(42, n_channels)
    data[73] = 0
    data[74] = 0
    for i in range(min(42, n_channels)):
        data[75 + i] = 1
    if starting_instruments:
        for i, idx in enumerate(starting_instruments[:min(42, n_channels)]):
            data[117 + i] = idx & 0xFF
    if channel_pan:
        for i, pan in enumerate(channel_pan[:min(42, n_channels)]):
            # Store as signed byte; clamp to -7..+7 per MS2 spec
            data[159 + i] = max(-7, min(7, int(pan))) & 0xFF
    def _write_count(offset: int, value: int):
        struct.pack_into('<H', data, offset, max(1, value))
    _write_count(243, n_tunings)
    _write_count(248, n_2op_inst)
    _write_count(253, n_4op_inst)
    _write_count(258, n_wav_inst)
    _write_count(263, n_patterns)
    _write_count(268, n_pitch_env)
    return bytes(data)

def _equal_temperament_tuning() -> bytes:
    buf = bytearray(208)
    for note in range(96):
        offset_cents = note * 128
        struct.pack_into('<h', buf, note * 2, offset_cents)
    name = b'Equal Temp.     '[:16]
    buf[192:208] = name
    return bytes(buf)

def build_tunings_chunk_data(n_tunings: int = 1) -> bytes:
    tuning = _equal_temperament_tuning()
    count_bytes = struct.pack('<H', n_tunings)
    return count_bytes + tuning * n_tunings

def _build_2op_instrument(
    opl4_regs: dict,
    tuning_idx: int = 0,
    name: str = '',
) -> bytes:
    buf = bytearray(30)
    buf[0] = tuning_idx
    reg_order = [0x20, 0x21, 0x40, 0x41, 0x60, 0x61, 0x80, 0x81, 0xE0, 0xE1, 0xC0]
    for i, reg in enumerate(reg_order):
        buf[3 + i] = opl4_regs.get(reg, 0) & 0xFF
    name_bytes = (name.encode('ascii', errors='replace') + b' ' * 16)[:16]
    buf[14:30] = name_bytes
    return bytes(buf)

def build_2op_instruments_chunk_data(
    instruments: list[tuple[bytes, str]],
) -> bytes:
    count = len(instruments)
    data = struct.pack('<H', count)
    for patch_bytes, name in instruments:
        opl4 = opll_patch_to_opl4(patch_bytes)
        data += _build_2op_instrument(opl4, tuning_idx=0, name=name)
    return data

def build_4op_instruments_chunk_data(n: int = 1) -> bytes:
    _EMPTY_4OP = b'\x00' * 25 + b'Empty Instrument'
    return struct.pack('<H', n) + _EMPTY_4OP * n

def build_wav_instruments_chunk_data(n: int = 1) -> bytes:
    _EMPTY_WAV = bytes([0x01, 0x00, 0x60, 0xFF, 0xFF]) + b'\x00' * 15 + b'Empty Instrument'
    return struct.pack('<H', n) + _EMPTY_WAV * n

def build_pitch_envelopes_chunk_data(n: int = 1) -> bytes:
    _EMPTY_PE = bytes([0x00, 0x0A, 0x02])
    return struct.pack('<H', n) + _EMPTY_PE * n


def _build_chunk(chunk_type, data):
    if not 0 <= chunk_type <= 8 or len(data) > MAX_PATTERN_CHUNK_SIZE:
        raise ValueError('MS2 standard chunk exceeds its type/16384-byte payload bound')
    return struct.pack('<BBH', chunk_type, 0, len(data)) + data


def _read_ms2_chunk_data(data, target_type):
    if data[:8] != MS2_SIGNATURE:
        raise ValueError('Invalid MS2 signature')
    pos = 8
    found = None
    sentinel = False
    while pos + 4 <= len(data):
        kind, version, size = struct.unpack_from('<BBH', data, pos)
        pos += 4
        if kind == 0:
            if version or size or pos != len(data):
                raise ValueError('Invalid MS2 sentinel or trailing data')
            sentinel = True
            break
        if version != 0 or not 1 <= kind <= 8 or size > MAX_PATTERN_CHUNK_SIZE:
            raise ValueError('Unsupported or malformed MS2 standard chunk')
        if pos + size > len(data):
            raise ValueError('Truncated MS2 chunk')
        if kind == target_type:
            if found is not None:
                raise ValueError('Split instrument/tuning libraries are not yet supported')
            found = data[pos:pos+size]
        pos += size
    if not sentinel:
        raise ValueError('Missing MS2 sentinel')
    return found


def _load_library_from_ms2(path, max_presets=15):
    data = Path(path).read_bytes()
    tuning = _read_ms2_chunk_data(data, 2)
    instruments = _read_ms2_chunk_data(data, 3)
    if tuning is None or instruments is None or len(tuning) < 2 or len(instruments) < 2:
        raise ValueError('MS2 library requires tuning and 2OP instrument chunks')
    n_tunings, = struct.unpack_from('<H', tuning)
    n_instruments, = struct.unpack_from('<H', instruments)
    if n_tunings < 1 or len(tuning) != 2 + n_tunings*208:
        raise ValueError('MS2 library tuning count/length mismatch')
    if n_instruments < max_presets or len(instruments) != 2 + n_instruments*30:
        raise ValueError('MS2 library requires fifteen complete ordered preset records')
    for i in range(n_instruments):
        if instruments[2+i*30] >= n_tunings:
            raise ValueError('MS2 library instrument references an invalid tuning')
    instruments = struct.pack('<H', max_presets) + instruments[2:2+max_presets*30]
    return tuning, instruments, n_tunings, max_presets


_EVENT_ARG_LEN = {0:1, 1:0, 2:1, 3:1, 4:1, 5:1, 6:1, 7:1, 8:1, 9:2, 10:1, 11:1, 12:1, 24:0}


def _encode_channel_in_pattern(events_at_steps):
    merged = {}
    for step, commands in events_at_steps:
        if not isinstance(step, int) or not 0 <= step < STEPS_PER_PATTERN:
            raise ValueError('MS2 event step must be 0..15')
        merged.setdefault(step, []).extend(commands)
    data, cursor = bytearray(), 0
    for step, commands in sorted(merged.items()):
        if len(commands) > 5:
            raise ValueError('More than five MS2 events in one step; refusing to spill or drop')
        if cursor < step:
            data.append(128 | (step-cursor))
        for command in commands:
            command = bytes(command)
            if not command or command[0] not in _EVENT_ARG_LEN or len(command) != 1 + _EVENT_ARG_LEN[command[0]]:
                raise ValueError('Malformed MS2 event bytes')
            data.extend(command)
        cursor = step
    data.append(128 | (STEPS_PER_PATTERN-cursor))
    return bytes(data)


def build_patterns_chunks(channel_event_lists, n_patterns, n_channels):
    if not 1 <= n_patterns <= MS2_MAX_PATTERNS or not 1 <= n_channels <= 18:
        raise ValueError('MS2 pattern/channel capacity exceeded')
    if len(channel_event_lists) != n_patterns:
        raise ValueError('MS2 pattern count does not match the projected list')
    blocks = []
    for pattern in channel_event_lists:
        if len(pattern) != n_channels:
            raise ValueError('MS2 channel count does not match the projected list')
        block = b''.join(_encode_channel_in_pattern(channel) for channel in pattern)
        if len(block) + 2 > MAX_PATTERN_CHUNK_SIZE:
            raise ValueError('A single MS2 pattern exceeds the chunk capacity')
        blocks.append(block)
    result, chunk, size = bytearray(), [], 2
    for block in blocks:
        if size + len(block) > MAX_PATTERN_CHUNK_SIZE:
            result.extend(_build_chunk(6, struct.pack('<H', len(chunk)) + b''.join(chunk)))
            chunk, size = [], 2
        chunk.append(block)
        size += len(block)
    if chunk:
        result.extend(_build_chunk(6, struct.pack('<H', len(chunk)) + b''.join(chunk)))
    return bytes(result)
