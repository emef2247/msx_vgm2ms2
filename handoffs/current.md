# C99 MS2 checkpoint — 2026-11-19

## Confirmed scope

Owner requested a C port and confirmed PC standard C, with the first milestone
limited to standalone VGM/VGZ -> native OPLL musical layer -> MS2. Work is in
G:/repository/emef2247/msx_vgm2ms2-dev, branch codex/ms2-c-port, from 48bab9c.
Python remains the differential reference and independent source/Blueprint route.
The C executable does not embed or launch Python. No Git remote is configured.

## Implemented and checked

- Portable C99 native OPLL gates/unknown fields/curves, custom voices and five
  rhythm families; exact source 44100-Hz uint64 times and ordered register evidence.
- MS2 projection uses checked rational target timing/ties-to-even, full-song lane
  allocation, explicit target losses and strict resource limits. Serialization is
  separate and preserves terminal NOTE_OFF and bounded pattern-chunk splitting.
- Recursive/default export, Python-style OUTPUT/sub/tracks/song.MS2 layout,
  separate _diagnostics_c evidence and SHA-owned pending/final publication.
  Source folders named tracks are not skipped without generated-output evidence.
- Core checkpoint d89e053; CLI/integration checkpoint e092f79. CMake builds and three CTest groups pass with GCC/WSL
  and MSVC19.34/Windows x64. Nineteen public OPLL inputs match Python native gates/
  curves/writes, target events and complete MS2 bytes on both compilers.
- Four C/Python differential methods pass. Final Windows CLI suite has seven
  methods: six pass and the POSIX symlink test is explicitly skipped. Earlier WSL
  CLI suite passed seven before the final folder-layout correction; do not claim
  that earlier run verifies the final POSIX layout.
- Positive VGZ checked with zlib in WSL; Windows build deliberately has no zlib
  and tests explicit rejection plus raw-VGM target-option parity.
- Existing Python target22/binary8 tests pass. C ratio arithmetic matched90000
  full-width random Python exact-rational cases in worker testing.

## Build and restart

See README/docs/c_port.md. Windows binary: build/c-windows/Release/export_ms2.exe.
MSVC test logs: build/c-windows-{build,tests,python-tests}.log. Final differential
evidence: outputs/ms2_c_differential_hvmsiv1m. Earlier WSL evidence:
outputs/ms2_c_differential_fjan2ihf. Generated artifacts remain outside Git.

The full Debug ASan/UBSan SHA test stalled and later WSL launches returned
Wsl/Service/ERROR_TIMEOUT. Release SHA vectors pass on both compilers; binary/
projection isolated sanitizer tests pass, but whole-converter sanitizers are
unresolved. CTest now has30-second bounds and separate test working directories.
The exact cause is not established; do not rewrite SHA merely from this incident.
Owner approved Ubuntu-22.04 restart. Owned sanitizer launchers/pending PID-specific
kill clients were stopped; `wsl --terminate Ubuntu-22.04` returned success.
Subsequent launch and shutdown requests remained unresponsive. Restart-Service
WslService was denied by Windows service permissions. WSL recovery remains open;
an administrator can restart that service. No repeated ASan run should follow
recovery automatically. Windows final verification is complete independently.

## Remaining limits

This milestone excludes C Blueprint/MIDI/reference VGM and other-chip native
analysis; use the preserved Python paths. Retaining omitted command locations
is not those chips' musical analysis. MS2 editor/audio/hardware and private-corpus
regression remain owner work. Windows reparse/non-ASCII/UNC behavior is not
certified; UNC is explicitly rejected. Publication is single-writer, not locked.

External notes belong in ../my-external-intelligence/msx_vgm2ms2/field_notes/;
commit/push separately and preserve unrelated private-repository outputs.

---

# Historical MS2 migration checkpoint — 2026-11-14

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
