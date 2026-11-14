# MS2 migration checkpoint — 2026-11-14

## Owner request and scope

Create G:/repository/emef2247/msx_vgm2ms2-dev from the current MSX musical-layer
baseline and port the old I:/wsl/repositories/emef2247/msx_vgm2ms2 target. The owner
confirmed that everything through musical_layer should follow msx_vgm2mml and the
output should be MS2 instead of production MML. Use the same AGENTS workflow and
external private field notes under ../my-external-intelligence/msx_vgm2ms2/field_notes.

## Implementation

- Baseline commits and old staged-change evidence: docs/migration/source_baselines.json.
- New branch: codex/ms2-musical-layer. Local Git repository; no new GitHub remote or push.
- MS2 target consumes NativePerformance directly; inherited shared code is unchanged.
- scripts/export_ms2.py and vgm2ms2.py produce tracks/*.MS2, source-reference VGM,
  Blueprint MML/MIDI and inspectable native/target diagnostics.
- Target scope: OPLL melody, custom patches, and named five-family rhythm approximations.
- Unsupported active sources require an explicit reported partial projection via --force.
- No silent pattern truncation or command spilling. Original staged writer patch preserved,
  not enabled as an unverified loudness calibration.

## Next allowed work

Validation completed: 30 MS2 target/binary/batch checks and 18 inherited native-source
checks passed. All 19 public OPLL fixtures generated MS2, reference VGM and Blueprint
MML/MIDI. All 1196 decoded target events matched projection CSV; generated MS2 payload
total was 23924 bytes. Reports: outputs/public_ms2_20261114_final/verification.json.
External field notes record the final evidence and rejected shortcuts.
README.md contains Japanese followed by English; the export_ms2 batch interface
accepts INPUT --outdir OUTPUT, preserving relative folders. The owner performs local_only regression and MS²
editor/emulator/hardware audition. Do not claim playback compatibility from validation.
Further sources and OPL4-specific synthesis calibration are separate target work.

## Must not happen

Do not modify the old source repository or current msx_vgm2mml repositories. Do not
copy private songs/libraries into Git. Do not feed target-frame timestamps back into
NativePerformance or make source products depend on MS2 success. Do not silently
replace missing libraries with Organ or drop the tail at the pattern limit.
