# juce-oracle

Differential oracle for [SYRP](https://github.com/SYRP-Foundation/SYRP), a Rust reimplementation of JUCE.

This repository builds real JUCE 9.0.4 and runs SYRP's parity scenarios against it to produce reference
outputs (JSON dumps, audio, images) with a hash manifest. SYRP's CI downloads those outputs by hash.

## Licence boundary

- This repository is licensed **AGPL-3.0-only** because it links JUCE under JUCE's AGPL option.
- JUCE is **not vendored**. CMake fetches it at configure time from the official repository, pinned to
  tag `9.0.4`, commit `3fb5cbc0340758596dac39f7c8de47d562b4896e`; configure fails on any other commit.
- It is never distributed with SYRP, and SYRP implementers never read this repository. Only reference
  outputs (the files listed in a manifest) cross over, which are observations of JUCE's behaviour.
- The scenario runner is written against JUCE's public API and documentation. Do not copy JUCE source,
  comments or tables into this repository.

## Build

Requirements: CMake 3.22+, a C++20 compiler, git, Python 3.10+ (tests and scripts only), and on Linux
the freetype and fontconfig development headers (see below).

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DJUCE_ORACLE_SCENARIOS_DIR=/path/to/SYRP/parity/scenarios   # optional, enables b2_syrp_scenarios_run
cmake --build build -j2
ctest --test-dir build --output-on-failure
cmake --install build --prefix dist      # dist/bin/juce-oracle
```

To reuse an existing JUCE clone, add `-DFETCHCONTENT_SOURCE_DIR_JUCE=/path/to/JUCE` (it must be at the
pinned commit).

The runner links `juce_core`, `juce_events`, `juce_data_structures`, `juce_cryptography`,
`juce_product_unlocking`, `juce_graphics`, `juce_audio_basics`, `juce_audio_formats` (WAV, AIFF, FLAC, MP3, Opus
and Ogg Vorbis codecs), `juce_audio_devices` and `juce_audio_processors_headless` only. It is a headless console app: curl, web views and the splash screen are disabled, and no GUI
module is linked and ALSA is off, so on Linux no ALSA, X11, GTK, WebKit or curl headers are needed (JUCE's
configure step probes for them and prints "not found"; that is harmless). On Linux, `juce_graphics` and
JUCE's build-time helper tool (`juceaide`, built during configure) do need the freetype and fontconfig
headers: `sudo apt-get install libfreetype-dev libfontconfig1-dev`.

## Run

```sh
juce-oracle run-all <SYRP>/parity/scenarios --out out/   # every scenario under a directory
juce-oracle run a.json b.json --out out/                 # individual files
juce-oracle hash <SYRP>/parity/scenarios                 # scenario-set hash and per-file hashes
juce-oracle kinds                                        # supported scenario kinds
juce-oracle version                                      # oracle and linked JUCE versions
```

Options for `run`/`run-all`: `--strict` (exit 4 if a scenario fails its `expect` block or is
unsupported), `--replace` (overwrite a previous oracle output directory; a directory without a
`manifest.json` is never deleted), `--label <name>` (platform label, default `<os>-<arch>`),
`--oracle-commit <sha>` and `--scenarios-commit <sha>` (recorded in the manifest).

Exit codes: 0 every scenario ran (pass, fail or unsupported), 1 some scenario could not be run (error),
2 usage, 3 output directory unusable, 4 `--strict` mismatch.

### Output layout

```
out/
  manifest.json                         run description and one entry per scenario
  SHA256SUMS                            every output plus manifest.json, `sha256sum -c` format
  scenarios/<scenario id>/<file>        outputs of each scenario (e.g. result.json, signal.wav)
```

`manifest.json` (`"format": "juce-oracle-manifest/1"`) records `juce` (tag, commit, version string),
`oracle` (version, commit), `platform` (label, os, arch, compiler), `scenario_set` (hash, count),
`summary` (counts per status) and `scenarios`: for each, `file`, `sha256` (of the scenario file), `id`,
`kind`, `status` (`pass`, `fail`, `error`, `unsupported`), optional `message`, and `outputs` (`path`,
`sha256`, `bytes`).

`fail` means JUCE did not behave as the scenario's `expect` block says. That is a finding for SYRP's spec
room, not a harness error; the observed behaviour is in the outputs either way.

Outputs are written byte-for-byte identically on every platform for the same behaviour (fixed JSON
layout, `\n` line ends, no timestamps or paths), so their hashes can be compared across platforms. The
exception is what JUCE itself takes from the clock: it goes in a file of its own, whose manifest entry has
`"varies_by_run": true`, and comparisons between platforms or with a release check only that it is there.

### Scenario-set hash

The release for a set of scenarios is found by its hash, which SYRP CI computes the same way:

1. Files: every `*.json` under the scenarios directory, at any depth, except `*.schema.json`.
2. File hash: SHA-256 (lower-case hex) of the file's bytes after replacing every CR LF with LF.
3. Set hash: SHA-256 of the UTF-8 text made of one line `<file hash>␠␠<relative path>\n` per file,
   paths `/`-separated and sorted in byte order.

`scripts/scenario_set_hash.py` is a reference implementation; `b2_scenario_set_hash_matches_reference`
checks the runner against it.

## Supported scenario kinds

A scenario's kind is the registered prefix that matches its `id` (longest match at a `/` boundary), or
its explicit `"kind"` field if it has one.

| Kind (id prefix) | What it does | Outputs |
|---|---|---|
| `state/value_tree/listener` | Builds `ValueTree` objects with the `setup` ops, attaches recording `ValueTree::Listener`s, runs the `steps`, records every callback heard during the steps in order, and compares them with `expect.calls` (`sequence`, `set` or `multiset`). | `result.json` |
| `state/formats` | Writes `ValueTree`s and `PropertiesFile`s in every form, and reads them, parts of them and other data back. | `result.json` |
| `maths/big_integer` | Runs each step on `BigInteger` and records its result. | `result.json` |
| `formats/wav` | Builds the scenario's files chunk by chunk, reads them with `WavAudioFormat`, and writes and re-reads files. | `result.json` |
| `formats/aiff` | Reads a file given as hex with `AiffAudioFormat`, or writes one and reads it back; records the fields in `record`. | `result.json` |
| `formats/flac` | Decodes FLAC files beside the scenario, and writes and decodes the schema's ramp signal with `FlacAudioFormat`. | `result.json` |
| `formats/mp3` | Decodes MP3 files beside the scenario with `MP3AudioFormat`. | `result.json` |
| `formats/opus` | Decodes Opus files beside the scenario, and writes and decodes the schema's tone with `OpusAudioFormat`. | `result.json` |
| `formats/ogg` | The same with `OggVorbisAudioFormat`. The files JUCE wrote are kept, for SYRP to decode. | `result.json`, `written_<step>.ogg` |
| `formats/manager` | Opens files with `AudioFormatManager` by path and as streams, and reads parts with `AudioSubsectionReader`. | `result.json` |
| `formats/sampler` | Renders notes with a `Synthesiser`, `SamplerVoice` and `SamplerSound`. | `result.json` |
| `midi/midi_file` | Reads MIDI files given as hex with `MidiFile`, with and without created note offs, and writes tracks. | `result.json` |
| `midi/ump` | Converts between MIDI 1.0 bytes and Universal MIDI Packets of either protocol. | `result.json` |
| `crypto/blow_fish` | `BlowFish` on word pairs and buffers (padding, byte order, bad buffers). | `result.json` |
| `crypto/rsa_key` | `RSAKey` text form, `applyToValue`, and properties every created pair shares. | `result.json` |
| `unlock/key_file` | `KeyGeneration` texts, and what `OnlineUnlockStatus::applyKeyFile` does with them, edited or not. | `result.json`, `generated.json` |
| `gfx/colours` | Looks names up with `Colours::findColourForName`; `found` is false when JUCE gave the default back. | `result.json` |
| `gfx/images` | Decodes image files, and applies `ImageConvolutionKernel`, `DropShadowEffect` and `GlowEffect`; records every pixel. | `result.json` |
| `gfx/paths` | Makes `Path` shapes and `PathStrokeType` outlines and records their flattened lines. | `result.json` |
| `gfx/render` | Draws clips, transforms, colours and gradients on an image with the software renderer; records every pixel. | `result.json` |
| `processors/plugin-list` | Writes `PluginDescription`s as XML and loads them back. | `result.json` |
| `devices/midi_collector` | Feeds a `MidiMessageCollector` and takes blocks from it in real time. | `result.json` (varies by run) |
| `devices/playback` | Renders `AudioTransportSource`, alone or through an `AudioSourcePlayer`, without a device. | `result.json` |
| `devices/state_xml` | Runs an `AudioDeviceManager` with devices the harness made up; records its state XML and what it restores. | `result.json` |
| `oracle/selftest` | Harness self-test (fixtures only): a triangle-wave WAV and a JSON summary. | `signal.wav`, `summary.json` |

`result.json` for `state/value_tree/listener` holds `observed` (the calls in the order JUCE made them;
tree, parent and child are given as the scenario name that referred to that data at the time, or a
sorted array of names when several did) and `check` (`status`, and the indices of `unmatched_expected`
calls and `unmatched_observed` calls).

The other kinds only observe: their scenarios have no `expect` block, so they pass when they ran.
`result.json` holds `observed`, one record per step (one in all for AIFF). Lists of numbers are on one line.
What to know when reading them:

- **BigInteger.** Results are signed base-16 text. `values` are parsed as magnitude and sign apart, so
  operands are the numbers the scenario wrote whatever `parseString` does with a minus sign; `parseString`
  steps record JUCE's own answer. `exponentModulo`, `inverseModulo` and `findGreatestCommonDivisor` steps run
  in child processes, because JUCE never returns for some operands: after 90 s the record has
  `"timed_out": true` in place of `result`.
- **Audio readers.** `read.opened` is false when JUCE made no reader. Samples are floats per channel;
  `null` marks a sample that depends on what memory held before the read: JUCE never wrote it, or made it from
  uninitialised memory, as for some truncated files. `undetermined_samples` counts them; when it is there, a
  number beside them may also not be from the file (zeros agree by chance). `undetermined_fields` does the same
  for the reader's other fields. The harness finds both by opening and reading every file twice, with
  different patterns in fresh memory (`src/MemoryFill.h`). Non-finite samples are
  the strings `"nan"`, `"inf"` and `"-inf"`. A read of more than 2^20 samples is `omitted`, and metadata past
  1000 pairs is counted in `metadata_pairs_omitted`. Metadata keys are the ones JUCE
  reports; the keys passed to the AIFF writer are the ones the AIFF reader reports.
- **Audio writers.** `writer_created` is false when the format refuses the options.
- **AIFF writes.** `metadata_passed` lists the pairs given to the writer. Loop ends are marker identifiers in
  AIFF, so a loop position without a cue gets an extra marker; text JUCE has no AIFF key for is listed in
  `text_without_a_key`.
- **Reads of files beside the scenario.** `file_sha256` identifies the input, because the scenario-set hash covers only JSON files.
- **MP3, Opus and Ogg samples** are floating-point decoder output, so their last bits may differ between platforms; SYRP
  compares them at its lossy-decode profile.
- **Ogg files.** Each file JUCE writes holds a random stream number, so its bytes are marked `varies_by_run`.
- **Format manager.** `registerBasicFormats` registers MP3 here, because this build turns it on; by default JUCE
  does not. On macOS it also registers JUCE's Core Audio format.
- **Sampler.** Blocks are also divided at each event, and events go straight to `noteOn` and `noteOff`, so they
  land on their frame with their exact velocity. A `MidiBuffer` would round the velocity to 7 bits.
- **Images.** `rows` has one string per row, with each pixel's unpremultiplied ARGB. Images that the harness makes
  are software images on every platform. JUCE decodes PNG, JPEG and GIF with system code on macOS.
- **Paths.** A line is `[x1, y1, x2, y2, closes]`, with 1 when it closes its sub-path. Dashes that are not all
  longer than zero run in a child process with a 10 s limit, because JUCE may never return.
- **MIDI files.** An event is `[timestamp, bytes]`, and a note on has a third entry: the index of its note off,
  or -1. `type` is null when JUCE did not report one. `seconds` holds the timestamps after conversion.
- **Packets.** JUCE's converter from packets to bytes handles one group, so each group gets its own.
- **Uninitialised memory.** MIDI steps run twice with different patterns in fresh memory; `"undetermined": true`
  replaces an answer that changed.
- **State formats.** Bytes are hex, and trees are lists of nodes in the notation of the scenarios' schema. A dump looks
  each value up by name, so for a repeated name every entry has the value that the name finds. `prefixes` has one
  entry per length, from 0. `asserted` lists the parts (or lengths) during which JUCE made a debug assertion.
  Every step runs in a child process with a 30 s limit: `"crashed": true` or `"timed_out": true` replaces the
  part that ended it, and the parts after it still run. `"out_of_memory": true` means that an allocation failed;
  except on Windows and with sanitizers the child has 4 GB of address space. Text that is not UTF-8 is
  `{"utf8": hex}`, and `large_binary` and `large_array` summarise values too large to list. The address JUCE writes for an object is recorded as
  `(address)`. Gzip bytes depend on the compressor, so compare them after decompression.
- **Rendering.** `rows` has unpremultiplied ARGB as `getPixelAt` gives it, and `premultiplied_rows` the stored pixels
  as ARGB, whatever their order in memory.
- **MIDI collector.** Times are milliseconds from the start and events are `[bytes, offset]`. `called_at` is when the
  call was really made: offsets follow the clock, so compare them within that lateness.
- **Playback.** Change messages are counted after the other values of a step or block were read.
- **Device state.** After a `devices` step with `"announced": true` the device type tells the manager about the new
  list, as JUCE's own types do. No platform device type is registered, and ALSA and JACK are not compiled in.
- **Key files.** Every step runs in a child process; `"crashed": true` or `"timed_out": true` replaces its
  answer if JUCE ends or never returns. `generated.json` holds each text with the clock (milliseconds) just
  before and after the call. The dates in a text are in the machine's time zone (UTC in CI). A text cannot be
  compared byte for byte, because it holds its creation time: compare what the `apply` steps report.

SYRP's crypto scenarios do not exist yet: `tests/fixtures/scenarios/crypto/` holds this repository's own.

Audio outputs are 32-bit float WAV (`WAVE_FORMAT_IEEE_FLOAT`, interleaved). PNG output is available
through `OutputSink::writeBytes` once a rendering kind exists.

## Adding a scenario kind

1. Create `src/kinds/<Name>Kind.cpp` with a class deriving from `oracle::ScenarioKind`
   (`src/ScenarioKind.h`): `getPrefix()` (the scenario-id prefix, e.g. `dsp/normalisable_range`),
   `getDescription()`, `getOutputs()`, and `run(scenario, scenarioFile, sink)`, which drives JUCE and writes outputs with
   `sink.writeJson`, `sink.writeWavFloat32` or `sink.writeBytes`, then returns `Outcome::pass/fail/error`.
   `src/kinds/Fields.h` reads fields strictly, and `writeObservations` writes `result.json` for kinds that
   only record. Outputs must not depend on the platform beyond JUCE's own behaviour.
2. Add a factory `makeXxxKind()` next to it, declare it in `ScenarioKind.h`, and add one line to
   `makeAllKinds()` in `src/ScenarioKind.cpp`.
3. Add the source to `target_sources` in `CMakeLists.txt`, and any JUCE module it needs to
   `target_link_libraries` (keep Linux system dependencies in mind).
4. Add a fixture scenario under `tests/fixtures/scenarios/<prefix>/` and a `b2_...` test in
   `tests/oracle_tests.py` (listed in `cmake/Tests.cmake`).

## CI and releases

`.github/workflows/oracle.yml` builds on `ubuntu-24.04`, `macos-26` and `windows-2022`, runs ctest, runs
every scenario in SYRP's `parity/scenarios` (from `SYRP-Foundation/SYRP`, ref `main` or the
`workflow_dispatch` input `syrp_ref`, resolved to one commit before the builds start, so that every platform
runs the same set), verifies the output, and uploads it as an artefact. While SYRP is
private, add a repository secret `SYRP_READ_TOKEN` (a fine-grained token with read access to SYRP's
contents). A Linux job also runs the tests under AddressSanitizer and UndefinedBehaviorSanitizer.

On `main` (push, the daily schedule, or a manual run with `publish`), the `publish` job runs
`scripts/publish_release.py`, which creates or updates the release **`scenarios-<scenario-set hash>`**
with these assets. A re-run with the same outputs uploads nothing; one that only adds outputs for scenarios
that were `unsupported` updates the assets; any other difference fails unless `replace_outputs` is set:

| Asset | Contents |
|---|---|
| `juce-oracle-<label>.tar.gz` | the output directory of one platform (`linux-x64`, `macos-arm64`, `windows-x64`) |
| `manifest-<label>.json` | that platform's manifest |
| `cross-platform.json` | output files and statuses that differ between platforms (ideally none) |
| `release.json` | tag, scenario set, JUCE tag and commit, oracle and SYRP commits, per-platform summary, asset list |

SYRP CI downloads by hash, for example:

```sh
gh release download "scenarios-$HASH" -R SYRP-Foundation/juce-oracle -p 'juce-oracle-linux-x64.tar.gz'
```

Only GitHub-owned actions are used, each pinned to a commit SHA; `scripts/lint_workflow.py`
(`b3_workflow_lint`) enforces that.

## Tests

`ctest` runs one test per behaviour, defined in `tests/oracle_tests.py`:

| Behaviour | Tests |
|---|---|
| B1 runner built against JUCE 9.0.4 | `b1_runner_reports_juce_9_0_4`, `b1_lists_supported_kinds`, `b1_cli_usage_errors_exit_2` |
| B2 scenarios in, outputs and hashed manifest out | `b2_value_tree_listener_fixtures_run`, `b2_big_integer_records_every_step`, `b2_big_integer_steps_that_never_return_time_out`, `b2_wav_reads_built_files_and_writes`, `b2_aiff_writes_and_records_requested_fields`, `b2_truncated_audio_is_reproducible`, `b2_flac_reads_files_beside_the_scenario`, `b2_flac_writes_the_ramp`, `b2_mp3_reads_files_beside_the_scenario`, `b2_midi_files_are_read_and_written`, `b2_ump_conversions_are_recorded`, `b2_opus_writes_the_tone`, `b2_ogg_keeps_the_file_it_wrote`, `b2_format_manager_opens_by_path_and_stream`, `b2_sampler_renders_notes`, `b2_images_are_decoded_and_filtered`, `b2_paths_are_flattened_and_stroked`, `b2_colour_names_are_looked_up`, `b2_crypto_records_layouts`, `b2_key_files_are_generated_and_applied`, `b2_mistyped_fields_are_errors`, `b2_selftest_writes_valid_wav`, `b2_manifest_hashes_match_outputs`, `b2_scenario_set_hash_matches_reference`, `b2_outputs_are_deterministic`, `b2_unsupported_kind_is_reported`, `b2_malformed_scenario_is_an_error`, `b2_refuses_non_empty_output_dir`, `b2_syrp_scenarios_run` (skipped without `JUCE_ORACLE_SCENARIOS_DIR`) |
| B3 publishing | `b3_workflow_lint` (skipped without PyYAML), `b3_release_dry_run` |
