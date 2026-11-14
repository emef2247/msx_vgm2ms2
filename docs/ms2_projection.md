# MS2 projection from the shared musical layer

## Boundary and inherited baseline

`Raw VGM -> native events/Segments -> NativePerformance -> MS2 target events -> MS2 binary`

The first three stages are inherited unchanged from msx_vgm2mml-dev at the commit
recorded in `migration/source_baselines.json`. MS2 does not consume MGSDRV MML,
reparse a reference VGM, or use the old MS2 repository's frame-based OPLL passes.
The inherited source parsers and compatibility exporters remain available.

The old msx_vgm2ms2 repository remains untouched. Selected format code, validation,
dump utilities and instrument constants are reused from its committed baseline.
Its staged writer experiment is saved in `migration/ms2_source_staged.patch` but
is not enabled: subtracting the entire note number from attenuation is a calibration
experiment, not an established mapping. Source index/worktree changes are not reset.
No private fixtures, MoonBlaster song libraries, reference songs, or binaries were copied.

## Initial target scope

- Native OPLL musical units map directly to MS2 OPL4 2OP FM parts.
- Preset numbers 1..15 select the inherited built-in OPLL-to-OPL4 approximations.
- Complete custom-patch identities are deduplicated by bytes and appended to the instrument table.
- Missing native reset fields are explicitly reported when assumed zero; source fields are not edited.
- Mid-gate voice and volume changes remain controls; pitch changes use LEGATO rather than NOTE_ON.
- BD, SD, TOM, CYM and HH use explicit named mappings. The inherited rhythm table orders HH/CYM
  differently from NativePercussion; index arithmetic is deliberately avoided.
- Rhythm is approximated using independent 2OP FM voices. This is not native OPLL rhythm synthesis.
- An unobserved rhythm stop uses one target step and is reported; no source stop is invented.
- Source channels are allocated over the whole performance, including mode changes. A single OPLL
  can require 9 melody lanes plus 5 drum lanes. Up to 18 FM lanes are allowed. Capacity overflow fails
  explicitly instead of silently dropping voices. Dual OPLL is possible only when total lane use fits.
- Other chips remain in native analysis and independent source products. Without `--force`, their
  presence blocks this limited MS2 route. With `--force`, omitted devices are listed in the target report.
- A non-OPLL-only song does not produce an empty successful MS2 file.

## Timing and target capacity

The only source clock is **integer VGM samples at 44100 Hz**. Video interrupt ticks,
MS2 steps and 8.8 timer-divider values are target quantities. Source units and controls
are immutable. There is no source rebase to a 1/60 second clock.

The inherited measured NTSC/PAL rates are retained as target calibration values,
not promoted to universal source-clock facts. Fractions are used for all time mapping:

`target_step_samples = 44100 * timer_divider / (256 * target_interrupt_hz)`

The automatic grid uses the common within-lane onset interval in target ticks divided
by two, bounded by the requested BPM sixteenth-note duration, with a one-target-tick
floor. A capacity floor may coarsen that automatic grid to retain the complete song.
`--ticks-per-step` instead selects an explicit target tick duration; it is quantized to
8.8 fixed point, reported, and never silently coarsened for capacity.

All event positions derive from absolute source timestamps. Positive gates receive at
least one target step; subsequent same-lane gates are shifted only when needed to keep
ordered off/on edges. Every target event retains original sample, target step and shift.
Internal changes which meet on one target step settle to the last observed state and
are reported. This is target approximation, not exact source timing equivalence.

Terminal NOTE_OFF is retained even when it needs a new pattern at an exact 16-step
boundary. Source trailing silence is included. More than 255 patterns fails without
truncation. More than five commands in a step fails without spilling or dropping bytes.
Pattern chunks are split at the inherited 16384-byte payload limit. Instrument event
indices and chunk fields must fit their encoded widths.

The local MS2 Appendix E and inherited dump decoder both define SongSettings+65 as
the literal song pattern count. The new target writes that count (not count minus one),
sets +66 to FF for no song loop, and clears reserved modulation-depth bits. These
correct legacy header assumptions without editing musical source information.

Source song-loop position remains in NativePerformance and source diagnostics.
Source-loop lowering into the MS2 song order is not implemented in this first port;
the target report identifies it. Do not claim that an editor's restart behavior restores
a source intro/loop boundary or source loop state.

## Instruments and calibration

The default does not require a local MoonBlaster instrument library. All 15 built-in
preset slots are generated. An explicit `--base-ms2` must be structurally valid and
contain at least 15 ordered preset instruments; it must not silently fall back to Organ.

The default `db` volume mapping is the old **committed implementation**, including
its existing compensation, not the staged experiment. It is inherited behavior, not
newly measured physical equivalence. `legacy` remains selectable. Further tone/level
calibration is a separate task after owner audition.

The inherited patch packer incorrectly decoded OPLL R3 feedback and waveform bits.
This port uses the same field definitions already present in the current MSX target:
FB=R3[2:0], DM=R3[3], DC=R3[4]. Isolated-bit tests cover all three fields.

The carried-over instrument constants have historical attribution comments. Their
exact acoustic equivalence is not established by this migration. Existing third-party
notices remain in force; newly audited preset tables must retain their own provenance.

## Outputs and diagnosis

`tracks/<stem>.MS2` is the target artifact. `tracks/<stem>.vgm` is a source-native
reference generated independently of MS2, retaining the source chip identities.
It is **not** an OPL4/MS2-rendered audition VGM.

`blueprint/<stem>.mml` and `.midi` are editable score products of the same inherited
source layer. They do not require successful MS2 projection. Multi-file Blueprint
allocation uses `.partNN` names.

`_diagnostics/<stem>/` contains inherited source dumps and new target artifacts:

- `<stem>.native_music.json` and per-record CSV: original musical evidence.
- `<stem>.ms2.events.csv`: source ID/channel/sample, target lane/step, opcode/value and displacement.
- `<stem>.ms2.lanes.csv`: device and part allocation.
- `<stem>.ms2.projection.json`: timing, capacity, assumptions, losses and omissions.
- `<stem>.products.json`: separate outcome for reference VGM, Blueprint and MS2.

The per-package `_diagnostics/results.csv` reports the MS2 outcome and independent
product paths; `listening_manifest.json` owns generated artifacts by SHA-256. Re-running
with `--force` replaces owned unchanged artifacts. User-edited or unowned artifacts are
preserved and reported; choose a clean outdir for intentionally replacing them.
Previously retained artifacts are not reported as newly generated successes.

## Validation boundary

Synthetic tests decode the generated pattern events and compare against the projected
plan: pitch, gate onset/continuation, volume, instruments, rhythm family, and terminal
NOTE_OFF. Tests cover capacity errors, omitted sources and batch layout/publication.
Public authored OPLL fixtures exercise the inherited source-analysis entry point.

These checks establish encoded structure and inspected projection behavior. They do
not establish MS² editor compatibility, emulator playback, physical MoonSound playback,
or perceived instrument quality. The owner runs local_only regression and audition.
