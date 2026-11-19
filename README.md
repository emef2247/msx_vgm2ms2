# msx_vgm2ms2

VGMの演奏を解析し、MoonSound Music Studio（MS²）で編集できる `.MS2` を生成します。
現行の `msx_vgm2mml` と同じmusical layerを使用し、MMLを経由せずMS2へ出力します。

現在のMS2出力は **OPLLのメロディ、ユーザー音色、5種類のリズム** が対象です。
OPLLとOPL4では音源の仕組みが異なるため、音色・リズム・時間は近似になります。
実機での再生確認は、これから行います。

## PC向けC99版

OPLLのVGM/VGZ入力からmusical layerを構築し、MS2を出力する経路をCへ移植しています。
変換器のビルド・実行にPythonは不要です。VGZ入力にはzlibを使用します。

```bash
cmake -S . -B build/c-release -DCMAKE_BUILD_TYPE=Release
cmake --build build/c-release
ctest --test-dir build/c-release --output-on-failure
build/c-release/export_ms2 INPUT --outdir OUTPUT
```

MS2は`tracks/<stem>.MS2`、C版の解析CSV・診断・所有権情報は`_diagnostics_c/`に出力します。
フォルダ入力と`--outdir`を使った一括変換に対応します。その他の音源を含む入力は、
`--force`で省略内容を報告したOPLL部分の変換ができます。編集済み・所有権のない出力は保護します。

今回のC版はMS2変換が対象です。Blueprint・MIDI・参照VGM・他音源の解析は、
以下のPython版で引き続き利用できます。[C版の構成・検証範囲](docs/c_port.md)を参照してください。

## Python版の変換

```bash
python scripts/export_ms2.py INPUT --outdir OUTPUT
```

INPUTにはVGM/VGZファイル、またはフォルダを指定できます。フォルダは再帰的に検索します。
入力以下のフォルダ構成を出力先にも保持します。`--outdir` を省略すると入力と同じ場所へ出力します。

```text
OUTPUT/<入力以下のフォルダ>/
  tracks/<stem>.MS2
  tracks/<stem>.vgm
  blueprint/<stem>.mml
  blueprint/<stem>.midi
  _diagnostics/<stem>/
  _diagnostics/results.csv
  listening_manifest.json
```

VGMは元音源のmusical layerから生成する参照用です。MS2／OPL4の再生音ではありません。
Blueprintはアレンジ用の下書きです。MS2への変換ができない場合も、これらの独立した出力を試みます。

再変換するときは `--force` を付けます。手で編集した出力は上書きせず、別の出力先で再生成してください。
OPLL以外の音源も含む入力では、`--force` により省略内容を記録したOPLL部分の変換ができます。

全オプションは `python scripts/export_ms2.py --help`、移植範囲と診断の説明は
[docs/ms2_projection.md](docs/ms2_projection.md) を参照してください。

## 開発

Python 3とWSLを使用します。ソース解析の基盤と互換コマンドはmsx_vgm2mmlから引き継いでいます。
移植元の版は [source_baselines.json](docs/migration/source_baselines.json) に固定しています。

```bash
python -m unittest discover -s tests/script -p 'test_ms2*.py' -v
```

音色の聴感、MS²での読込みと演奏、local_onlyデータのリグレッションは別途確認します。

---

# msx_vgm2ms2 — English

Convert VGM performances into editable MoonSound Music Studio (`MS²`) `.MS2` files.
The source analysis and musical layer follow the current msx_vgm2mml baseline.
MS2 is generated directly from that musical layer, without converting through MML.

The initial MS2 output supports **OPLL melody, custom instruments and five rhythm
families**. Instruments, rhythm and timing are approximated for OPL4. Real-hardware
playback has not yet been verified.

## Standalone C99 converter for PCs

The OPLL VGM/VGZ -> native musical layer -> MS2 route is ported to C99. Building
and running the converter does not require Python. zlib enables VGZ input.

```bash
cmake -S . -B build/c-release -DCMAKE_BUILD_TYPE=Release
cmake --build build/c-release
ctest --test-dir build/c-release --output-on-failure
build/c-release/export_ms2 INPUT --outdir OUTPUT
```

MS2 files go to `tracks/<stem>.MS2`; C-native/target diagnostics and ownership
records go to `_diagnostics_c/`. Recursive batch conversion preserves relative
folders. `--force` permits reported OPLL-only partial projection and replacement
of owned, unchanged outputs; edited or unowned files remain protected.

This first C milestone targets MS2 conversion. Blueprint, MIDI, reference VGM
and other-chip native analysis remain available through the Python implementation.
See [C architecture and validation](docs/c_port.md).

## Batch conversion

```bash
python scripts/export_ms2.py INPUT --outdir OUTPUT
```

INPUT accepts a VGM/VGZ file or a directory. Directories are searched recursively,
and relative input folders are preserved beneath OUTPUT. Without `--outdir`, each
package is written beside its source file.

```text
OUTPUT/<relative-input-folder>/
  tracks/<stem>.MS2
  tracks/<stem>.vgm
  blueprint/<stem>.mml
  blueprint/<stem>.midi
  _diagnostics/<stem>/
  _diagnostics/results.csv
  listening_manifest.json
```

The VGM is an independent source-native reference, **not an MS2/OPL4 rendition**.
Blueprint MML/MIDI provide an editable score. These products are attempted even when
MS2 target conversion is unavailable.

Use `--force` when regenerating owned outputs. User-edited files are preserved;
choose another output directory to generate a fresh set. For inputs containing
additional chips, `--force` also permits an OPLL-only MS2 projection with explicit
omission diagnostics.

All options are listed by `python scripts/export_ms2.py --help`.
See [docs/ms2_projection.md](docs/ms2_projection.md) for scope and diagnostics.

## Development

Python 3 and WSL are the primary environment. Shared source analysis and inherited
compatibility commands come from msx_vgm2mml. Exact baseline commits are recorded in
[source_baselines.json](docs/migration/source_baselines.json).

```bash
python -m unittest discover -s tests/script -p 'test_ms2*.py' -v
```

Automated checks and public authored fixtures cover file structure and target-event
projection. MS² editor loading, audition, hardware playback and local_only regression
remain separate verification steps.
