"""MoonSound Music Studio projection of immutable source-native musical units.

The source clock is integer VGM samples. MS2 video ticks and step positions are
explicit target quantities; no MML or legacy frame-based OPLL passes are used.
"""
from collections import Counter, defaultdict
from dataclasses import asdict, dataclass
from fractions import Fraction
import csv
import json
import math
import struct

import ms2_binary as binary


class MS2ProjectionError(ValueError):
    pass


@dataclass(frozen=True)
class MS2Event:
    source_id: str
    device_id: str
    source_channel: int
    source_sample: int
    target_channel: int
    target_step: int
    opcode: int
    value: int | None
    shift_samples: float
    reason: str = ''


@dataclass(frozen=True)
class MS2Projection:
    events: tuple
    mappings: tuple
    report: dict
    data: bytes

    def dump(self, folder, stem):
        from pathlib import Path
        root = Path(folder)
        root.mkdir(parents=True, exist_ok=True)
        (root / f'{stem}.ms2.projection.json').write_text(
            json.dumps(self.report, indent=2) + '\n', encoding='utf-8')
        for label, rows, fields in (
            ('events', [asdict(event) for event in self.events], list(MS2Event.__dataclass_fields__)),
            ('lanes', list(self.mappings), ['device_id', 'section', 'source_channel', 'target_channel'])):
            with (root / f'{stem}.ms2.{label}.csv').open('w', newline='', encoding='utf-8') as f:
                writer = csv.DictWriter(f, fieldnames=fields)
                writer.writeheader()
                writer.writerows(rows)


def _at(curve, sample):
    value = None
    for at, item in curve:
        if at <= sample:
            value = item
    return value


def _pitch(hz):
    if hz is None or not math.isfinite(hz) or hz <= 0:
        raise MS2ProjectionError('Sounding OPLL unit has no usable source-native pitch')
    note = round(69 + 12 * math.log2(hz / 440)) - 12
    if not 0 <= note <= 95:
        raise MS2ProjectionError(f'Pitch {hz:g} Hz is outside MS2 C1..B8')
    return note


def _clock(performance, lanes, bpm, ticks_per_step, timer, video):
    if not math.isfinite(bpm) or bpm <= 0:
        raise ValueError('BPM must be finite and positive')
    if timer not in (0, 1) or video not in ('ntsc', 'pal'):
        raise ValueError('Invalid MS2 timer/video selection')
    hz = Fraction('50.214039335288' if timer == 1 or video == 'pal' else '59.988527908187')
    if ticks_per_step is not None:
        if not math.isfinite(ticks_per_step) or ticks_per_step <= 0:
            raise ValueError('Ticks per MS2 step must be finite and positive')
        divider = round(Fraction(str(ticks_per_step)) * 256)
        strategy = 'explicit_target_video_ticks'
    else:
        intervals = Counter()
        for starts in lanes.values():
            ordered = sorted(set(starts))
            for a, b in zip(ordered, ordered[1:]):
                frames = round((b - a) * hz / 44100)
                if frames > 0:
                    intervals[frames] += 1
        # Follow the old IOI/2 grid idea, on source-sample onsets only.
        requested = max(256, round(hz * 3840 / Fraction(str(bpm))))
        if intervals:
            mode = min(intervals, key=lambda x: (-intervals[x], x))
            requested = min(requested, 256 * max(1, mode // 2))
        # Leave one full pattern for terminal off/collision displacement.
        capacity = math.ceil(Fraction(performance.end_sample, 44100) * hz * 256 / (254 * 16))
        divider = max(requested, capacity, 1)
        strategy = 'source_onset_ioi_half_with_explicit_pattern_capacity_floor'
    if not 1 <= divider <= 65535:
        raise MS2ProjectionError('MS2 timer divider is outside its 16-bit 8.8 range')
    samples_per_step = Fraction(44100 * divider, 256) / hz
    return divider, samples_per_step, dict(
        source_clock_hz=44100, source_time_domain='original_source_samples',
        target_interrupt_hz=float(hz), target_timer_divider=divider,
        target_step_samples_numerator=samples_per_step.numerator,
        target_step_samples_denominator=samples_per_step.denominator,
        target_ticks_per_step=divider / 256, requested_bpm=bpm, grid_policy=strategy)


def project_ms2(performance, *, stem='song', bpm=120, timer=0, video='ntsc',
                ticks_per_step=None, base_ms2=None, force=False,
                force_stereo=False, vol_map='db'):
    """Return validated MS2 bytes and an inspectable target plan, without editing input."""
    devices = {d.device_id: d for d in performance.devices}
    voices = {v.voice_id: v for v in performance.voices}
    units = sorted((u for u in performance.units if devices[u.device_id].chip == 'opll'
                    and u.section == 'fm'), key=lambda u: (u.device_id, u.channel, u.start_sample, u.unit_id))
    drums = sorted((e for e in performance.percussion if devices[e.device_id].chip == 'opll'),
                   key=lambda e: (e.device_id, e.instrument_family, e.start_sample, e.event_id))
    omitted = []
    active_ids = {record.device_id for record in (*performance.units, *performance.percussion, *performance.pcm_assets)}
    active_ids.update(control.device_id for control in performance.controls)
    active_ids.update(device.device_id for device in performance.devices
                      if any(packet.chip == device.chip for packet in performance.pcm_packets))
    for device in performance.devices:
        if device.chip != 'opll' and device.device_id in active_ids:
            omitted.append(dict(kind='unsupported_source_device', device_id=device.device_id,
                                source_chip=device.chip))
    if omitted and not force:
        raise MS2ProjectionError('MS2 currently projects OPLL only; use --force for a reported partial projection')
    if not units and not drums:
        raise MS2ProjectionError('No OPLL melody or percussion is available for MS2')
    lane_starts = defaultdict(list)
    for unit in units:
        lane_starts[unit.device_id, 'fm', unit.channel].append(unit.start_sample)
    for event in drums:
        lane_starts[event.device_id, 'rhythm', event.instrument_family].append(event.start_sample)
    keys = sorted(lane_starts, key=lambda key: (key[0], key[1], str(key[2])))
    if len(keys) > 18:
        raise MS2ProjectionError(f'MS2 2OP FM channel capacity exceeded: {len(keys)}/18')
    channels = {key: index for index, key in enumerate(keys)}
    mappings = tuple(dict(device_id=key[0], section=key[1], source_channel=key[2],
                          target_channel=channels[key]) for key in keys)
    divider, step_samples, timing = _clock(performance, lane_starts, bpm, ticks_per_step, timer, video)
    def step(sample):
        return round(Fraction(sample, 1) / step_samples)

    if base_ms2:
        tuning_data, instrument_data, n_tunings, count = binary._load_library_from_ms2(str(base_ms2), max_presets=15)
        if count < 15:
            raise MS2ProjectionError('A base MS2 library must contain all 15 OPLL preset slots')
        instruments = [instrument_data[2+i*30:2+(i+1)*30] for i in range(15)]
    else:
        tuning_data = binary.build_tunings_chunk_data(1)
        n_tunings = 1
        instruments = [binary._build_2op_instrument(binary.opll_patch_to_opl4(binary.OPLL_ROM_PATCHES[i]),
                        name=binary.OPLL_PRESET_NAMES[i]) for i in range(1, 16)]
    losses, assumptions, custom = [], [], {}
    def instrument(identity):
        if identity not in voices:
            raise MS2ProjectionError(f'Unknown native OPLL voice: {identity}')
        params = dict(voices[identity].parameters)
        number = params.get('instrument')
        if number is None:
            assumptions.append(dict(kind='unwritten_instrument_assumed_custom', voice_id=identity))
            number = 0
        if number:
            if not 1 <= number <= 15:
                raise MS2ProjectionError(f'Invalid OPLL preset {number}')
            return number - 1
        patch = params.get('custom_patch', ())
        if len(patch) != 8:
            raise MS2ProjectionError('Custom OPLL voice must contain eight observed/reset fields')
        if any(value is None for value in patch):
            assumptions.append(dict(kind='unwritten_custom_patch_fields_assumed_reset_zero', voice_id=identity))
        patch = bytes(0 if value is None else value for value in patch)
        if patch not in custom:
            custom[patch] = len(instruments)
            instruments.append(binary._build_2op_instrument(binary.opll_patch_to_opl4(patch),
                               name=f'User {len(custom)}'))
        return custom[patch]
    drum_indices = {}
    names = {'BD': 'BD1', 'SD': 'SD1', 'TOM': 'TOM1', 'HH': 'CLOSED HH', 'CYM': 'CYM'}
    for family in sorted({e.instrument_family for e in drums}):
        if family not in names:
            raise MS2ProjectionError(f'Unsupported OPLL rhythm family {family}')
        record = next(row for row in binary.MS2_RHYTHM_INSTRUMENTS if row[1].strip() == names[family])
        _, name, tuning, registers = record
        raw = bytearray(30)
        raw[0] = tuning
        raw[3:14] = registers
        raw[14:30] = name.encode('ascii').ljust(16, b' ')[:16]
        drum_indices[family] = len(instruments)
        instruments.append(bytes(raw))
    events = []
    def emit(source_id, device, source_ch, sample, channel, at, opcode, value=None, reason=''):
        if value is not None and not 0 <= value <= 255:
            raise MS2ProjectionError('MS2 event parameter exceeds its byte range')
        events.append(MS2Event(source_id, device, source_ch, sample, channel, at, opcode, value,
                              float(at * step_samples - sample), reason))
    cursor = defaultdict(int)
    for unit in units:
        channel = channels[unit.device_id, 'fm', unit.channel]
        if unit.end_sample == unit.start_sample:
            losses.append(dict(kind='zero_duration_source_gate_not_sounded', source_id=unit.unit_id))
            continue
        start = max(step(unit.start_sample), cursor[channel])
        stop = max(start + 1, step(unit.end_sample))
        changes = sorted({unit.start_sample} | {at for curve in (unit.pitch_curve, unit.volume_curve, unit.voice_curve)
                         for at, _ in curve if unit.start_sample < at < unit.end_sample})
        projected = {}
        for sample in changes:
            at = min(stop - 1, max(start, step(sample)))
            if at in projected:
                losses.append(dict(kind='same_step_internal_controls_settle_to_last', source_id=unit.unit_id,
                                   source_sample=sample, target_step=at))
            projected[at] = sample
        previous = None
        for at, sample in sorted(projected.items()):
            note = _pitch(_at(unit.pitch_curve, sample))
            voice = instrument(_at(unit.voice_curve, sample))
            level = _at(unit.volume_curve, sample)
            if level is None:
                assumptions.append(dict(kind='unwritten_volume_assumed_zero_attenuation', source_id=unit.unit_id))
                level = 0
            volume = binary.opll_vol_to_ms2_vol(level, mode=vol_map, ms2_note=note)
            current = note, voice, volume
            if previous is None or voice != previous[1]:
                emit(unit.unit_id, unit.device_id, unit.channel, sample, channel, at, 4, voice)
            if previous is None or note != previous[0]:
                emit(unit.unit_id, unit.device_id, unit.channel, sample, channel, at,
                     0 if previous is None else 2, note, 'gate_on' if previous is None else 'held_pitch_change')
            if previous is None or volume != previous[2]:
                emit(unit.unit_id, unit.device_id, unit.channel, sample, channel, at, 5, volume)
            previous = current
        emit(unit.unit_id, unit.device_id, unit.channel, unit.end_sample, channel, stop, 1, reason='gate_off')
        cursor[channel] = stop
    for event in drums:
        channel = channels[event.device_id, 'rhythm', event.instrument_family]
        start = max(step(event.start_sample), cursor[channel])
        end_sample = event.stop_sample
        stop = max(start + 1, step(end_sample)) if end_sample is not None else start + 1
        if end_sample is None:
            losses.append(dict(kind='unobserved_rhythm_stop_uses_one_target_step', source_id=event.event_id))
        level = _at(event.volume_curve, event.start_sample)
        if level is None:
            assumptions.append(dict(kind='unwritten_rhythm_volume_assumed_zero_attenuation', source_id=event.event_id))
            level = 0
        emit(event.event_id, event.device_id, -1, event.start_sample, channel, start, 4, drum_indices[event.instrument_family])
        emit(event.event_id, event.device_id, -1, event.start_sample, channel, start, 0, 36, 'approximated_2op_drum')
        emit(event.event_id, event.device_id, -1, event.start_sample, channel, start, 5,
             binary.opll_vol_to_ms2_vol(level, mode=vol_map, ms2_note=36))
        for sample, level in event.volume_curve:
            if event.start_sample < sample and (end_sample is None or sample < end_sample) and level is not None:
                at = min(stop - 1, max(start, step(sample)))
                emit(event.event_id, event.device_id, -1, sample, channel, at, 5,
                     binary.opll_vol_to_ms2_vol(level, mode=vol_map, ms2_note=36))
        emit(event.event_id, event.device_id, -1, end_sample if end_sample is not None else event.start_sample,
             channel, stop, 1, reason='rhythm_gate_off' if end_sample is not None else 'target_audition_gate_off')
        cursor[channel] = stop
    if len(instruments) > 256:
        raise MS2ProjectionError(f'MS2 instrument event index capacity exceeded: {len(instruments)}/256')
    # Stable off-before-inst-before-note-before-volume ordering at gate boundaries.
    priority = {1: 0, 4: 1, 0: 2, 2: 2, 5: 3}
    events.sort(key=lambda e: (e.target_step, e.target_channel, priority[e.opcode], e.source_sample))
    # Multiple control updates at one quantized step have one settling state.
    collapsed = {}
    for event in events:
        key = event.target_channel, event.target_step, event.opcode
        if key in collapsed:
            losses.append(dict(kind='same_step_control_replaced', source_id=event.source_id,
                               source_sample=event.source_sample, target_step=event.target_step, opcode=event.opcode))
        collapsed[key] = event
    events = sorted(collapsed.values(), key=lambda e: (e.target_step, e.target_channel, priority[e.opcode]))
    last_step = max([step(performance.end_sample)] + [e.target_step for e in events])
    n_patterns = last_step // 16 + 1  # Includes a terminal NOTE_OFF exactly on a pattern boundary.
    if n_patterns > binary.MS2_MAX_PATTERNS:
        raise MS2ProjectionError(f'MS2 pattern capacity exceeded: {n_patterns}/255; increase --ticks-per-step')
    n_channels = max(1, len(keys))
    patterns = [[[] for _ in range(n_channels)] for _ in range(n_patterns)]
    grouped = defaultdict(list)
    for event in events:
        grouped[event.target_step, event.target_channel].append(
            bytes((event.opcode,)) if event.value is None else bytes((event.opcode, event.value)))
    for (at, channel), commands in sorted(grouped.items()):
        if len(commands) > 5:
            raise MS2ProjectionError(f'MS2 per-step event capacity exceeded on channel {channel}, step {at}')
        patterns[at // 16][channel].append((at % 16, commands))
    initial = [0] * n_channels
    for channel in range(n_channels):
        initial[channel] = next((e.value for e in events if e.target_channel == channel and e.opcode == 4), 0)
    pan = [-7 if c % 2 == 0 else 7 for c in range(n_channels)] if force_stereo else None
    settings = binary.build_song_settings_data(description=stem[:65], n_patterns=n_patterns,
        n_tunings=n_tunings, n_channels=n_channels, n_2op_inst=len(instruments),
        timer=timer, timer_divider=divider, starting_instruments=initial, channel_pan=pan)
    # Appendix E: literal song length; FF means no song loop. Keep reserved
    # modulation bits clear. The legacy writer used last-index and restart=0.
    settings = bytearray(settings)
    settings[65] = n_patterns
    settings[66] = 255
    settings[70] = 0
    data = (binary.MS2_SIGNATURE + binary._build_chunk(1, settings)
        + binary._build_chunk(2, tuning_data)
        + binary._build_chunk(3, struct.pack('<H', len(instruments)) + b''.join(instruments))
        + binary._build_chunk(4, binary.build_4op_instruments_chunk_data(1))
        + binary._build_chunk(5, binary.build_wav_instruments_chunk_data(1))
        + binary.build_patterns_chunks(patterns, n_patterns, n_channels)
        + binary._build_chunk(8, binary.build_pitch_envelopes_chunk_data(1)) + binary._sentinel_chunk())
    from ms2_validate import validate_ms2_bytes
    errors = validate_ms2_bytes(data)
    if errors:
        raise MS2ProjectionError('MS2 validation failed: ' + '; '.join(errors[:3]))
    if performance.song_loop_sample is not None:
        losses.append(dict(kind='source_song_loop_not_encoded', source_sample=performance.song_loop_sample))
    report = dict(status='success', source_sha256=performance.source_sha256, timing=timing,
        source_end_sample=performance.end_sample, target_end_step=last_step, patterns=n_patterns,
        channels=n_channels, instruments=len(instruments), events=len(events), bytes=len(data),
        supported_route='native_opll_to_ms2_2op_fm', omitted=omitted, losses=losses,
        assumptions=assumptions, volume_mapping=vol_map,
        maximum_shift_samples=max((abs(e.shift_samples) for e in events), default=0),
        delayed_gate_count=sum(e.reason == 'gate_on' and e.target_step > step(e.source_sample) for e in events),
        maximum_gate_start_delay_samples=max((max(0, e.shift_samples) for e in events if e.reason == 'gate_on'), default=0),
        source_native_modified=False, reference_vgm_policy='unprojected_source_native_performance',
        rhythm_policy='2op_approximation_not_native_OPLL_rhythm_synthesis')
    return MS2Projection(tuple(events), mappings, report, data)
