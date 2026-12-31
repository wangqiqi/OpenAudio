# Changelog

All notable changes to OpenAudio are documented in this file. Older
references to `.growing/research/` paths point at the maintainer-local
(gitignored) copy; current decision summaries live in
[docs/decisions.md](docs/decisions.md).

## [Unreleased]

## [1.11.0] - 2026-12-31

### Added

- **audiocodecs**: `ChunkedReader` (new public header
  `<oa/audiocodecs/stream.hpp>`) — pull-based chunked decoding for WAV, MP3 and
  OGG Vorbis. `open_file`/`open_memory` sniff the container and decode in
  caller-sized chunks (`read_next` returns at most `chunk_frames` frames; EOF is
  an OK status holding an empty `AudioBuffer`, so no new status code is
  introduced). Content larger than the whole-buffer 1 GiB PCM cap now streams in
  constant memory — a real 60-minute stereo WAV (~1.27 GB of float PCM) decodes
  at ~4 MB peak RSS — while the whole-buffer API keeps its frozen cap contract.
  Numerically identical to the whole-buffer paths (same decoder, same order).
- **core**: `AudioBuffer::adopt(std::vector<float>&&, num_frames, format,
  offset = 0)` — construct a buffer by moving in an already-decoded PCM vector
  (O(1) heap steal) instead of copying into a fresh allocation.

### Changed

- **audiocodecs**: the FLAC, OGG and Opus decode paths now steal their
  accumulated PCM into the output `AudioBuffer` via `AudioBuffer::adopt` instead
  of allocating a second full-size buffer and memcpy'ing across it. Peak RSS on
  large files drops ~40% (measured peak RSS 241,388 KB → 139,400 KB on a
  5-minute Opus); output
  and every cap/reject path are unchanged. The FLAC finish also shed a by-value
  deep copy of its accumulation at the call site.

### Fixed

- **audiocodecs**: all six decode surfaces (MP3, WAV both paths, AIFF,
  FLAC, Opus, OGG Vorbis) now cap decode-time PCM allocation at 1 GiB —
  a multiplication-overflow-safe product check guards every
  `AudioBuffer` allocation, and the three accumulation loops (stb_vorbis
  drain, FLAC write callback, Opus packet decode) cut off early at the
  same cap. Hostile inputs that drove multi-gigabyte allocations from
  small files — libFuzzer caught a 2390-byte crafted MP3 at 4.43 GB peak
  RSS (CI run 52250692309) — are now rejected fast with
  `StatusCode::OutOfMemory` naming the cap (`1073741824`). Public API
  and numerical behavior unchanged (rejection paths only); the archived
  OOM artifact is pinned as a corpus regression
  (`tests/fuzz/corpus/mp3/regression_oom_xing.mp3`) with a resident
  driver (`oa_test_oom_repro`).
- **audiocodecs**: the OGG Vorbis surface now caps every stb_vorbis-internal
  allocation (setup + decode temp) through a fixed 64 MB buffer — a second
  libFuzzer OOM (CI run 52260701299) had a 2497-byte crafted comment header
  claim ~2 GB string lengths, driving a 2.05 GB peak RSS through stb's
  overcommitted allocation and its EOF-blind fill loop. Overflow is now
  rejected before any page is touched, with `StatusCode::OutOfMemory`
  naming the cap (`67108864`); the artifact is pinned as a corpus
  regression (`tests/fuzz/corpus/ogg/regression_oom_comment.ogg`). Measured
  peak RSS: 2,093,824 KB → 3,584 KB.
- **audiocodecs**: FLAC `decodeMemory` type-confusion fix — the memory path
  passed a `FlacMemSource*` as libFLAC's single `client_data` slot while the
  write/metadata/error callbacks cast it to `FlacContext*`, so any valid FLAC
  corrupted the source pointer and segfaulted (FOLLOWUP-FLAC-MEM, High;
  reachable only in `WITH_FLAC` builds). Both structs merged into one client
  type; regression-tested with a bit-exact `decodeMemory == read()` test and
  a new `.flac` fuzz surface (feed function + engine target + corpus seeds) —
  the missing fuzz coverage was the other half of why the bug went
  undetected.
- **audiocodecs**: OGG Vorbis stereo fix — `drain_stb_vorbis` copied
  `n×channels` floats contiguously out of stb's per-channel `outputs[0]`
  buffer, so stereo streams heap-over-read and produced planar samples
  instead of the interleaved `AudioBuffer` contract (FOLLOWUP-OGG-STEREO).
  Now interleaved per-channel (mono output bit-identical); the stereo
  identity test (whole-buffer == streaming, file + memory factories) is
  unlocked by the new stereo fixture `tone_stereo_44100.ogg`.
- **audiocodecs**: OGG near-cap hostile-header guard — a stream whose setup
  consumption lands close to the 64 MB cap could reach stb's unchecked
  `make_block_array` NULL path and crash instead of rejecting cleanly
  (FOLLOWUP-OGG-NEARCAP). All four stb open sites (whole-buffer + streaming,
  memory + file) now probe the header with a reduced budget (cap − 8 MiB
  structural decode-temp bound − 1 MiB margin) before the real open;
  near-cap headers reject with the same `StatusCode::OutOfMemory` contract
  and invalid streams keep their exact prior behavior. Demonstrated with a
  generated 58.7 MiB-setup hostile fixture pinned as a corpus regression.

## [1.10.3] - 2026-12-28

Patch — the in-tree AIFF / AIFF-C reader lands and the mel front-end
contract is pinned (SPRINT-009, TASK-351~352; the only public-surface
addition is the `kAiff` format enum); the Windows shared-build symbol
export plus the fuzz-corpus line-ending pin (FOLLOWUP-CI-1, run
51238133879) harden the Windows CI path.

### Added

- **audiocodecs**: an in-tree AIFF / AIFF-C reader (`aiff_io.cpp`, no
  third-party code). `FORM`/`AIFF`/`AIFC` chunk walking, `COMM` parsing with
  the 80-bit IEEE extended sample rate decoded from its sign/exponent/fraction
  fields (never routed through a host float), and `SSND` big-endian PCM
  8/16/24/32-bit → float32. AIFF-C is accepted only for the uncompressed
  `compressionType` codes `NONE`/`twos`/`sowt`; anything else reports
  `NotImplemented` naming the code. Wired into the two-level dispatch
  (`.aiff`/`.aif` extensions + `FORM`+`AIFF`/`AIFC` magic sniffing) and the
  public `FileFormat` enum as `kAiff`. No AIFF writer in this batch —
  `write()` to `.aiff` reports `NotImplemented` (TASK-352).
- **tests**: deterministic AIFF fixtures generated in-tree by
  `tests/unit/gen_aiff_fixtures.py` (a hand-rolled big-endian writer —
  Python's `aifc` module is gone in 3.12): 440 Hz sine at 16 kHz mono in
  8/16/24-bit PCM plus an `fl32` AIFF-C rejection fixture. Round-trip tests
  assert the analytic source parameters (sample rate, channels, frame count,
  peak/mean within one quantization step, 440 Hz ±10% via zero crossings),
  the extension and magic-sniff dispatch hits, the `NotImplemented` and
  `IoError` rejection paths, and the absence of an AIFF writer (TASK-352).
- **features**: the mel/mfcc public headers now state the front-end contract
  outright — HTK mel scale (`2595·log10(1 + f/700)`), unnormalized triangles,
  no pre-emphasis and no per-frame DC removal, symmetric-Hann window and
  `n_fft/2` two-sided center padding, `fmin` default 0 (the kaldi convention
  is 20 Hz), plus a table of the known systematic differences against
  librosa / torchaudio (Slaney scale + area normalization) and the in-tree
  kaldi front end (same HTK scale, but pre-emphasis 0.97, DC removal, povey
  window, `FLT_EPSILON` log floor). `docs/modules.md` carries the same note
  on the `features` row (TASK-351).
- **tests**: an interop golden pins the shared subset of the two mel front
  ends — the `features` and the ASR-private `kaldi_fbank` filterbanks are
  compared band-for-bin against frozen HTK references, and the same kaldi
  weights are summed + logged through both paths. The tolerances are tight
  enough that switching either side to a Slaney scale fails the test
  (TASK-351). No numerical behaviour changed.
- **docs**: the ROADMAP ledgers the 2026-12-23 five-domain
  external-absorption survey (audio IO / features / applications /
  annotation tools / learning) as v1.x exploration-round candidates; the
  rejection items carry verified licenses and are ledgered so they are
  not re-surveyed.

### Changed

- **packaging**: the vcpkg port, Homebrew formula and `examples/consumer`
  pins refresh to the v1.10.2 tarball, closing the lockstep window that
  release opened; the consumer README's pinned-tag note follows.

### Fixed

- **build**: Windows shared (DLL) builds export all compiled module
  symbols (`WINDOWS_EXPORT_ALL_SYMBOLS` in `oa_add_module`), so a
  dependent module such as `oa_dsp.dll` links against `oa_core.lib`
  without per-declaration `__declspec(dllexport)` annotations; the
  Windows CI job gains a static/shared linkage matrix that builds and
  tests both.
- **ci**: `.gitattributes` pins `tests/fuzz/corpus/** -text` — a CRLF
  smudge on Windows checkouts broke the corpus `SHA256SUMS` hash that
  `oa_test_fuzz_corpus_sha256` verifies on every ctest run (CI run
  51238133879, FOLLOWUP-CI-1); the same rule the repo already applies
  to `samples/testdata/**`.

## [1.10.2] - 2026-12-23

Patch — internal convergence and a documentation/code hygiene sweep
(SPRINT-007~008, TASK-343~350); no public API, build-option or behaviour
change. A from-scratch full build is warning-free for the first time.

### Changed

- **audiocodecs**: `write_opus_file` folds its inline tmp+rename into the
  shared `internal/oa_internal/atomic_write.hpp` helper — the fifth copy
  of the pattern, which hid behind `WITH_OPUS` and was verified with a
  real `WITH_OPUS=ON` build (TASK-343). The repo now has exactly one
  atomic-write implementation.
- **dsp / analysis**: the last two `-Wall -Wextra` warnings are closed —
  `fft.cpp` drops a write-only thread-local, `vad_neural.cpp` compares
  chunk sizes as `int64` (TASK-349).
- **packaging**: the vcpkg port, Homebrew formula and `examples/consumer`
  pins refresh to the v1.10.1 tarball, closing the lockstep window that
  release opened.
- **internal**: 17 verified-unused includes removed across 11 files and
  one zero-reference constant dropped (TASK-350; two transitively-needed
  `<cmath>` includes were restored by the clean-rebuild gate and are now
  marked do-not-remove).

### Added

- **docs**: the README gains a Mermaid module dependency graph — a
  complete direct-dependency view, two-way machine-checked against
  `OA_DEPS_*` (29 edges, zero unfaithful, zero missing).
- **docs**: the CHANGELOG `[Unreleased]` gate is open; the ROADMAP ledgers
  carry their close-out annotations, the FB/S tables are banner-marked as
  fully landed, and the gui module's zero-call public setters are ledgered
  (A-10, kept by decision).
- **docs**: `StatusOr` documents its contract (value precondition, failure
  form), the three `opencv_bridge` converter throws join the
  `api-conventions.md` exemption list with matching header comments, and
  the architecture layers tree now mirrors `OA_DEPS_*`.

## [1.10.1] - 2026-12-23

Patch — internal structure, documentation and packaging hygiene only; no
public API, build-option or behaviour change (SPRINT-004~006, TASK-331~342).

### Changed

- **internal**: the gui annotation-save path adopts the shared atomic-write
  helper (`internal/oa_internal/atomic_write.hpp`), so the whole repo has
  a single atomic-write implementation (TASK-334). `keys::` key codes move
  from `annotation_editor.hpp` to `message.hpp` — they are part of the
  `Message::key` contract, and no consumer needed to change (TASK-339);
  the help-overlay height assertion flips to the legal editor→widget
  direction, making the gui file-level dependency graph one-way
  (TASK-340). No include changes are required for any consumer of either
  move: both are header-internal relocations.
- **annotation**: `textgrid.cpp` splits into a private
  `textgrid_parser` translation unit (704 → 143 lines in the main file),
  mirroring the json split; pure structural move, reviewer-verified
  verbatim (TASK-336).
- **packaging**: the vcpkg port, Homebrew formula and `examples/consumer`
  pins refresh to the v1.10.0 tarball, closing the lockstep window the
  v1.10.0 release opened (TASK-331).
- **test**: `test_gui.cpp` reorganises its anonymous main blocks into
  twelve named `test_*()` sections with a file-top index; same
  assertions, same order (TASK-341).

### Added

- **docs**: `docs/decisions.md` — the committed ledger of eight shipped
  design decisions (decision / rejected alternative / cost / status), the
  public substitute for the lost maintainer-local research records; every
  dangling `research/` citation in ROADMAP, docs, source comments and
  AGENTS.md now points there (TASK-332, TASK-337, TASK-338).
- **docs**: admission rules for the repo-level `internal/` shared tree in
  AGENTS.md — cross-module consumption, ≥2 converging implementations, no
  public dependency (TASK-333).
- **docs**: ROADMAP architecture-assessment ledger (A-1~A-8) recording
  the post-v1.10.0 structure review; A-5 (gui module split) is ledgered
  with four decidable upgrade criteria after git history refuted its
  change-frequency premise (TASK-342). CI evidence for the first
  v1.10.0 run is recorded there too (8/10 jobs green; the two reds are
  ledgered as follow-ups) (TASK-335).

## [1.10.0] - 2026-12-23

Semver minor — user-visible behavior changes and new options, no breaking
changes. Closes the 2026-12-23 whole-repo health check: the pre-check
hardening batch (TASK-282~292) plus SPRINT-001~003 (TASK-301~330, the
FB-1~8 / S-1~17 ledgers). The CMake `project(VERSION)` bump precedes the
tag, so the v1.10.0 tarball is version-consistent.

### Added

- **fuzz**: in-tree fuzzing infrastructure (TASK-284~286, 304, 318) —
  five parser surfaces (WAV `decodeMemory`, JSON v2, TextGrid, CTM, RTTM)
  get feed-function fuzz entries over a committed seed corpus pinned by
  `SHA256SUMS` (the SPRINT-22 hostile `sample_rate` regression is kept as
  a permanent replay case). Dual stack: a plain-main replay driver
  (`oa_test_fuzz_replay`) feeds the corpus through ctest on every
  toolchain, and clang-only libFuzzer engine targets sit behind
  `BUILD_OA_FUZZ` (default OFF) driven by a dedicated CI job — corpus
  replay runs first as the regression gate on every push, then each
  engine target gets a 120 s timebox with crash artifacts uploaded on
  failure (grown corpus lives only in the job cache; committed seeds
  stay byte-stable, and their checksums are verified in ctest, TASK-319).
  MP3/OGG decode surfaces join as fuzz targets (TASK-304), and the Opus
  decoder gains a fuzz surface with its pending buffer capped at 1 MB
  (TASK-318). `docs/testing.md` gains the fuzzing policy: crash workflow,
  corpus rules, and a pre-registered degradation trigger. No public API
  changed.
- **asr**: bundle MANIFEST admission is fail-closed with a new
  `allow_legacy` opt-in (TASK-303): a bundle whose MANIFEST does not pass
  license admission is rejected at load unless the caller explicitly sets
  `allow_legacy` — the option defaults to off.
- **ci**: `tts` and `generation` join the default CI build job (TASK-302)
  — previously neither was built there; `oa_test_dsp` is gated on
  `analysis`+`features` like the golden suites (TASK-301) and prints
  per-section progress markers, so a wedge on a slow runner pinpoints its
  section instead of staying silent (TASK-292).
- **ci**: the MemorySanitizer job is stabilized end to end (TASK-282,
  287, 290, 291, 317): the MSan libc++ runtimes build pins clang and
  links the system unwinder (LLVM 19's runtimes build rejects the
  libunwind-runtime combination); the job runs RelWithDebInfo instead of
  Debug — SPIKE-289 root-caused the "intermittent hangs" to slow runner
  VMs (3.8–7.6× slowdown), not a tree bug — restoring full `oa_test_dsp`
  / `oa_itest_wav_tsm` coverage; `oa_test_audioio` is excluded at the
  ctest level (uninstrumented system libasound false positive; TSan and
  ASan+UBSan keep exercising it); a watchdog dumps thread stacks on
  wedges; and `scripts/check_msan_job.py` runs as a structure-check step.
- **gui**: buttons gain hover and disabled visual states (TASK-288): idle
  light-gray, hover white, pressed gray, disabled dark-gray with muted
  text; hover tracks routed mouse moves and never consumes them, and the
  states are pixel-tested in `oa_test_gui`.

### Changed

- **docs**: the tts/version facade docs and README describe the shipped
  piper-vits-1 reality instead of the old "stub" wording (TASK-313); the
  C API docs record `oa_read_wav` as format-dispatched, not WAV-only
  (TASK-312); `StreamingFbank`'s buffer memory boundary is documented
  (TASK-323); the ROADMAP technical-debt ledger is closed out after
  SPRINT-003 (TASK-325~330) and the 2026-12-23 health-check ledger
  recorded.
- **packaging**: the vcpkg port, Homebrew formula and `examples/consumer`
  `FetchContent` pin refresh to the **v1.9.0** tarball (TASK-308, FB-8) —
  the v1.9.0 tag itself shipped with the pins still at v1.8.1 (the S-13
  lockstep debt recurring); they refresh again for v1.10.0 once its
  tarball exists.
- **build**: `OA_DEPS_tts` / `OA_DEPS_generation` drop the unused
  `dsp`/`dnn` declarations (TASK-314, ledger S-2) — dependency-graph
  honesty.
- **dnn**: the ONNX Runtime version announcement goes through the log
  policy instead of a direct write (TASK-315).
- **asr**: the whisper energy-VAD reuses the already-resampled mono 16k
  clip instead of resampling a second time (TASK-322) — one resample per
  utterance now.
- **asr**: the `asr.cpp` god file splits into `whisper_frontend`
  (log-mel front end), `whisper_decode` (decode + transcript) and
  `transcript_util.hpp` — pure structural moves (TASK-324); the moonshine
  encoder shape is read from `Session::inputInfo` instead of parsed out
  of error text (TASK-320).
- **internal**: the SPRINT-003 structural convergences — three
  atomic-write implementations collapse into `internal/oa_internal/
  atomic_write.hpp` (TASK-327), the X11 dlopen loader is shared between
  `gui` and `highgui` (TASK-329), `annotation`'s `json.cpp` splits into
  parser/schema translation units (TASK-328), `run_x11` routes through a
  module-private `WindowBackend` interface (TASK-330), and
  `Session::outputInfo` is documented as having no in-tree consumer
  (TASK-326). No public surface or behavior change.

### Fixed

- **asr**: sherpa offline transducer `<unk>` frames no longer leak into
  the transcript (TASK-325, SPIKE-309) — user-visible behavior change.
  Upstream sherpa-onnx treats `unk` like blank in the offline decoder;
  the in-tree greedy search only skipped `kBlankId`, so `unk` tokens
  could surface in the output (a fake-backend regression test pins
  `w5<unk>w6` → `w5w6`).
- **audiocodecs**: a WAV `sample_rate` above `INT_MAX` — narrowing from
  `uint32` to a negative `int` and slipping past the `== 0` guard into
  buffer construction — is now rejected (TASK-283); `read()` and
  `decodeMemory()` both return the "bad format fields" status. Found by
  the fuzz spike that seeded TASK-284.
- **dnn**: MANIFEST-declared bundle file paths go through
  `resolveInBundle`, which rejects `../` traversal and absolute paths
  (TASK-305) — a MANIFEST can no longer point a declared file outside
  the bundle directory.
- **tts**: the voice-config JSON reader bounds recursion depth at 256
  (TASK-306) and rejects malformed numbers and `\u` escapes (TASK-316).
- **asr**: `Recognizer::create` honors `Options.backend` on all creation
  paths (TASK-307) — the requested backend can no longer be silently
  ignored; `reset()` surfaces a re-initialization failure instead of
  swallowing it (TASK-321).
- **onekey**: `onekey_start.sh` enumerates the built samples dynamically
  instead of a hardcoded list, and the `default`/`speech` profile aligns
  with the CMake default build set (TASK-310, TASK-311).

## [1.9.0] - 2026-12-20

### Added

- **audiocodecs**: multi-format dispatching reader/writer — MP3 (vendored
  dr_mp3, public domain) and OGG Vorbis (vendored stb_vorbis, PD/MIT) decode
  in the default build; FLAC and Opus decode/encode behind `WITH_FLAC` /
  `WITH_OPUS` (BSD-3 libFLAC 1.5.0 / libopus 1.5.2); `FileFormat` enum with
  extension + magic-sniffing dispatch and an explicit error contract;
  `EncodeParams.opus_bitrate_kbps`; new CC0/PD fixtures under
  `samples/testdata/formats/`.
- **analysis**: `NeuralVad` / `vadNeural` — silero-vad v5 ONNX through
  `oa::dnn` (external MIT bundle, MANIFEST license-checked), streaming chunk
  feed with context ring + segment merging; `analysis` now depends on `dnn`.
- **dnn**: external model-bundle MANIFEST + license admission
  (`BundleManifest` / `BundleLicensePolicy`, default-reject allowlist) and
  rank-0 scalar tensor support.
- **asr**: `Transcript` now carries word/segment timestamps (whisper
  timestamp tokens + character proportioning); `Recognizer::create` enforces
  the bundle MANIFEST when present; `scripts/verify_real_models.py` runs the
  real-model suites against a pinned ONNX Runtime.
- **asr**: sherpa-onnx offline transducer bundles — a second ASR family
  routed by the MANIFEST `architecture = sherpa-zipformer-transducer` key
  (encoder/decoder/joiner int8 ONNX + `tokens.txt`, filenames declared in
  the MANIFEST). The in-tree front end reproduces the kaldi fbank the
  zipformer models were trained on (povey window, 0.97 pre-emphasis with
  the `d[0] *= 1-p` variant, DC-offset removal, reflected frame edges, HTK
  mel 20–7600 Hz, log floored at `FLT_EPSILON`) and the greedy transducer
  loop emits tokens per frame until blank; `verify_real_models.py --suite
  sherpa-offline` verifies against the Apache-2.0 zipformer-small bundle's
  own ground truth.
- **asr**: `StreamingRecognizer` — incremental recognition for sherpa-onnx
  streaming zipformer2 bundles (`architecture = sherpa-zipformer-streaming`):
  `acceptWaveform()` feeds arbitrary-size chunks, `partial()` reads the
  running hypothesis, `finish()` flushes the remaining frames plus a
  zero-padded final window (idempotent), `reset()` starts a fresh utterance.
  The stateful encoder (96 cached tensors + embed_states + processed_lens)
  is initialized from the graph-declared shapes and driven by the ONNX
  metadata (`T`, `decode_chunk_len`); chunk size never changes the
  transcript. The kaldi fbank front end moved into a module-private shared
  header, identical for the offline and incremental paths.
  `verify_real_models.py --suite sherpa-stream` verifies against the
  streaming bundle's ground truth.
- **dnn**: `Session::inputInfo()` / `outputInfo()` / `metadata()` expose the
  loaded graph's I/O descriptions (name/type/shape, dynamic axes as −1) and
  ONNX custom metadata; `registerBackend()` accepts runtime backend
  factories (tests, plugin hosts) with the built-in names protected.
- **tts**: `synthesizePhonemeIds()` — the phoneme-id layer of piper VITS
  voices through `oa::dnn`, loaded from MANIFEST bundles
  (`architecture = piper-vits-1`, `model` + `voice_config` keys, license
  fail-closed). The voice config reader is a small in-tree JSON subset
  parser (sample rate, inference scales, phoneme id map with BOS/EOS);
  bare phoneme ids are wrapped in the voice's BOS/EOS and synthesized to
  mono float PCM at the voice's sample rate; multi-speaker exports get
  `sid` from the graph inputs. `verify_real_models.py --suite tts`
  synthesizes "ni3 hao3" with the MIT + CC0-dataset zh_CN-chaowen-medium
  voice.
- **asr**: moonshine tiny-en joins the MANIFEST-routed families
  (`architecture = moonshine`: raw-waveform encoder + merged cache-branch
  decoder + binary tokenizer). Root-caused via SPIKE-281 (gdb cross-check
  against the moonshine-voice reference loop): the merged decoder emits the
  full encoder cross-attention K/V only on the first step (use_cache_branch
  = false) — harvesting them once there fixes the one-token-then-EOS
  hallucination every ORT build showed; `verify_real_models.py --suite
  moonshine` is re-enabled and green.
- **asr**: word-level timestamps now snap onto frame-energy valleys
  (route B refinement, TASK-280): after the character-proportioned
  spreading, each segment's internal word edges move to the nearest valley
  of the smoothed frame energy within 0.15 s (the same radius and
  semantics the annotator's `--asr` prefill has used since SPRINT-13),
  keeping word order, gapless spans and the segment bounds anchored.
  Snapping is a refinement: a VAD/valley failure leaves the
  character-weighted edges in place with a log line, never a failure.
  This surfaced and fixed a TASK-271 segment-chaining defect — the
  segment after a timestamp boundary started at the freshly constructed
  RawSegment's unbounded sentinel (`end = -1`) instead of the boundary
  just consumed, so every post-first-boundary segment began at -1 s and
  the word times were systematically ~1 s early.
- **tts**: `synthesize(text)` runs the full chain (decision D1 route
  (d)+(a)): the voice bundle's lexicon segment (MANIFEST `lexicon` key,
  entries → phoneme symbols generated offline with pypinyin via
  `scripts/build_piper_lexicon.py`, phrase readings overriding character
  defaults for multi-pronunciation words like 银行) plus an in-tree
  G2P-lite (longest-match tokenizer, whitespace skipping, explicit
  out-of-vocabulary errors listing the offending characters — digits and
  latin letters stay unsupported rather than guessed). Bundles without a
  lexicon keep the text entry an explicit error.
- **scripts**: `verify_optional_codec.py` — fail-closed `WITH_FLAC` /
  `WITH_OPUS` stack checks in dedicated build trees.
- **ci**: a MemorySanitizer job joins the workflow — clang, Debug, with
  `-fsanitize=memory -fsanitize-memory-track-origins`, building an
  MSan-instrumented libc++/libc++abi in-job (the runner's prebuilt
  libstdc++ is uninstrumented; a plain MSan build false-positives
  wholesale). Same module list and test invocation as the TSan job;
  structural check via `scripts/check_msan_job.py`, ROADMAP job count
  now nine.
- **gui/samples**: `oa::gui::draw_help_overlay` — a deterministic bottom
  key-help strip (dark backdrop, "key action" pairs drawn with the built-in
  5x7 font), plus a `?` key toggle in the `player` and `annotator`
  interactive windows: the key help now lives on the window surface instead
  of a one-shot stdout line (review-2026-12.md P2). Headless pixel-tested in
  `oa_test_gui`.

### Changed

- **docs**: README / architecture / modules / building / api-conventions /
  samples guides aligned with the multi-format codecs, neural VAD, bundle
  MANIFEST and timestamp APIs; fail-closed verification scripts documented;
  `OA_DEPS_asr` drops the unused `features` dependency.
- **highgui**: every renderer now paints a corner unit line — `0s … Ns`
  time endpoints on `renderWaveform`, the `-80dB 0dB` dB span on
  `renderSpectrogram` (renderMel is linear by contract and stays
  unlabeled) — in the empty state too, drawn as a
  white core over a +1px black shadow via a private 5x7 glyph subset
  (glyphs mirror `oa::gui`'s hand-authored table; highgui still cannot
  include oa/gui headers — module layering). Headless-pixel-tested in
  `oa_test_highgui` (frozen corner regions, empty and non-empty states).
- **highgui**: `renderWaveform`'s envelope color changed from
  RGB(80,200,255) to RGB(60,110,210), matching `oa::gui` WaveformView's
  default (`colors::blue`) — one waveform palette across the two renderers
  (review-2026-12.md P2). The envelope algorithms stay per-renderer by
  contract, now documented on `highgui.hpp` and `waveform_view.hpp`; both
  test suites pin the aligned color.
- **packaging**: the vcpkg port, Homebrew formula and `examples/consumer`
  `FetchContent` pin all track **v1.9.0** (url + recomputed tarball sha256 +
  version + `GIT_TAG`); the previous release left them at v1.8.1 (the S-13
  lockstep pattern, closed here). No public API or behaviour delta.

### Fixed

- **gui**: the X11 backend now resolves KeyPress keysyms shift-aware.
  `XLookupKeysym` with column 0 ignores the event's Shift modifier, so a
  shifted glyph (`?` — Shift+/ on US layouts, uppercase letters, ...) reached
  widgets as its unshifted base keysym (`/`, lowercase, ...). Every key the
  editor binds was unshifted, so the gap stayed latent until the `?`
  key-help toggle (this release's Added entry) became the first shifted
  binding; the backend now consults column 1 when Shift is held and mapped.

- **annotation**: the TextGrid parser no longer hangs on any byte outside
  its token alphabet (e.g. `{` or `,`): the tokenizer's word branch
  never advanced on such bytes and grew its token vector without bound
  — a ~500-byte file with one stray character pinned a core and ate
  memory geometrically until OOM. The parser now skips the offending
  byte and reports malformed input via `InvalidArg` as before. Caught
  by the new deterministic random-feed guardrail `oa_test_fuzz_parsers`
  (JSON / TextGrid / WAV parse surfaces; review-2026-12.md P2).

### Removed

- **research/**: the internal decision/spike/comparison records
  (`research/decisions/`, `research/spikes/`, `research/comparisons/`,
  14 tracked files) exit the repository and become a local-only,
  gitignored directory — now housed at `.growing/research/` alongside
  the ecosystem surveys. Public-facing docs (`README.md`,
  `docs/README.md`) no longer link into it; the shipped behavior those
  records describe stays documented in `docs/` and in the CHANGELOG
  entries below (older references to `research/` paths point at the
  maintainer's local copy).

## [1.8.1] - 2026-12-13

Research/docs-only close-out of the forced-alignment route A question
(SPRINT-16). **Documentation and research records only — no code changes**:
no public API, build option, or behaviour delta from v1.8.0; the version
bump exists to keep releases auditable and the tarball self-consistent
(S-13 policy: the bump precedes the tag).

### Added

- **research**: the `whisper-tiny_timestamped` bundle record
  (`research/decisions/dnn-real-models.md`, SPRINT-16 section) — the fp32
  conversion of the Apache-2.0 base is pinned by `SHA256SUMS` (identity by
  checksum, not by name: same-named "_timestamped" assets exist that are
  NOT permissive); output counts measured on load — encoder 1 ·
  `decoder_model` **21** · `decoder_with_past_model` **13** against the
  baseline bundle's 1/17/17, the delta being the exposed cross-attention
  signal; license posture recorded (no license tag on the HF conversion,
  treated as a mechanical conversion of the permissive base).
- **research**: forced-alignment route A final verdict
  (`research/spikes/forced-alignment.md`) — **route A3 stands**: the
  bundle's `decoder_with_past_model.onnx` exposes `cross_attentions.0..3`
  in-graph (post-softmax), no torch and no graph surgery needed; the
  official alignment heads (`[[2,2],[3,0],[3,2],[3,3],[3,4],[3,5]]`) all
  land on layers 2–3 and are confirmed against the bundle's
  `generation_config.json`. The zero-torch prototype (numpy +
  onnxruntime, openai/whisper `timing.py` pipeline) measured word-start
  MAE **110.0 ms** (continuous speech) / **293.6 ms** (pause-dense) /
  **201.8 ms** overall against two CC0 goldens — inside the frozen
  200–500 ms band: **no production**, 1.8 ms above the line, thresholds
  not relaxed. Route B (character-count spreading + energy-valley
  snapping, SPRINT-13) stays the only in-tree alignment path; a future
  restart would point the same prototype at whisper-base/small.
- **docs**: ROADMAP status reference point and the exploration-round
  notes rewritten to record the route A no-production verdict
  (SPRINT-16) and the v1.8.0 close-out state.

### Changed

- Release housekeeping: CMake `project(VERSION)` bumped to 1.8.1 before
  the tag; `packaging/` templates and `examples/consumer` pin will be
  refreshed to the v1.8.1 tag archive in the follow-up docs commit.

## [1.8.0] - 2026-12-13

Unified release after the dev/main dual-session merge: the First Batch
close-out (SPRINT-14) and second-batch P1 (SPRINT-15) from the 2026-12
six-dimension review `docs/review-2026-12.md`, plus the six P2 items
picked from the parallel dev session (FB-1 atomic persistence had landed
separately in 1.7.0's follow-ups). Two new public APIs ship with this
release: the core log hook (`oa::set_log_sink` / `oa::log_line`) and
extension-dispatched annotation I/O (`oa::annotation::load_doc_any` /
`save_doc_any`) — a SemVer minor bump, no breaking changes. Cut with the
CMake `project(VERSION)` bump **ahead of** the tag: the v1.8.0 tarball is
self-consistent, settling the IOU left by v1.7.0 (review item S-13).

### Added

- **ci**: `annotation` and `gui` join the default and ASan+UBSan CI jobs —
  the seven `test_annotation*` / `test_gui*` targets had never been built
  or run in CI (the default job also installs `libx11-dev`, headers only:
  the X11 backends still `dlopen` libX11 at runtime).
- **dnn**: the linked ONNX Runtime version is announced once, on the first
  successful env creation (`dnn::onnxruntime: runtime version ...`) —
  `ONNXRUNTIME_ROOT` is an unchecked free path and a header/lib mismatch
  is silent UB. `docs/building.md` gains an "ONNX Runtime version"
  section pinning the tested release (1.26.0).
- **gui**: in-session save for the annotator window (Ctrl+S; only a
  successful write clears the dirty flag), an unsaved-changes close guard
  (the first close defers and the status line explains; the second goes
  through), and the save destination next to the input WAV when `--save`
  is absent.
- **core**: a minimal log hook (`oa::set_log_sink`) — silent degradations
  (unknown dnn backend name, unrecognized ASR language) now report
  instead of vanishing; the library still logs nothing by default.
- **tests**: `oa_test_testdata_sha256` verifies `samples/testdata/
  SHA256SUMS` on every ctest run; error-injection assertions for the
  audioio device-failure and asr no-model paths.
- **annotation**: `load_doc_any` / `save_doc_any` — extension-dispatched
  document I/O in the library (JSON by default, TextGrid/RTTM/CTM by
  suffix), so samples and tools stop re-implementing the dispatch.
- **samples**: one shared PPM writer (`samples/common/write_ppm.hpp`)
  for the player and annotator renders; the player validates numeric
  stdin arguments instead of `atoi`-ing them and tells zero-frame WAV
  files apart from real silence with an empty-state note.
- **highgui**: renders share one empty-state fill, and waveforms draw a
  full-scale reference line so amplitude graphs read without guessing.

### Fixed

- **annotation**: non-finite times (±inf, NaN) are rejected at every
  entry — TextGrid's number scanner, the NIST time parser, and the
  model-layer `interval_malformed` — instead of reaching Praat/NIST
  output as corrupt timestamps.
- **asr**: defensive sweep of the decode pipeline — corrupt tokenizer
  files no longer throw out of `stoi`, the argmax reads its vocab
  dimension from the tensor instead of the whisper-tiny constant, empty
  decoder/encoder outputs and mismatched KV output counts return
  `BackendError`, and `Recognizer::transcribe` rejects empty buffers.
- **capi**: no C++ exception can escape an `extern "C"` entry any more —
  `OA_CAPI_TRY_STAT` / `OA_CAPI_TRY_HANDLE` guard every entry that calls
  library code or allocates (an escaping exception ran `std::terminate`
  in the host process; `oa_read_wav`'s library call, the FIR/convolve
  vector constructions, and the whole analysis/features/ops files had no
  guards at all). `oa_istft` also rejects non-positive `n_frames`/`n_bins`
  before any size math (a negative int wrapped to a huge `size_t` read
  past the buffers; same guard as `oa_istft_channels`), and
  `oa_audio_num_samples` saturates at `INT_MAX` instead of wrapping
  negative past ~2^31 samples.
- **audiocodecs**: the WAV frame math is bounded instead of wrapping —
  the read side rejects data chunks implying more than `INT_MAX` frames
  (8-bit mono >2 GiB used to wrap the count negative and throw through
  `StatusOr`), and the write side rejects payloads past the uint32 RIFF
  size ceiling instead of writing a corrupt header.
- **samples**: the annotator `--window` session passes a ~30 Hz tick hook
  (same throttle as the player), so the advertised Space transport
  actually advances the playhead; the player stops and reports
  "DEVICE ERROR (write failed)" in the status line when the audio device
  write fails, instead of ghost-playing a dead transport.
- **gui / highgui**: the X11 error handler is now actually installed —
  `XSetErrorHandler` takes only the handler, not a `(Display*, handler)`
  pair; the previous two-argument form passed the `Display*` in the
  handler register position under SysV ABI, so the "print and continue"
  handler guarded nothing and the first X protocol error killed the
  process. The gui loop also quits when the window is destroyed
  externally (some window managers close without delivering WM_DELETE —
  previously the loop kept blitting the dead window forever), and
  `run_x11`'s fallback declaration matches the header signature again
  (the drift was a link error on non-Linux platforms). Both X11 loaders
  also `dlclose` after a partial symbol load instead of leaking one
  dlopen reference per retry.
- **audioio**: the first `alsa` dynamic load runs under `std::call_once`
  (player/writer threads racing in on first use previously double-opened
  libasound and tore the Api struct); 16/32-bit WAV samples are decoded
  through `memcpy` instead of unaligned `reinterpret_cast` reads (UB on
  strict-alignment targets, benign on x86/ARM64).
- **docs**: the onekey profile help now matches `profile_build_list()`
  output; README/`samples/README` cover PNG output, the gui samples, and
  the `--asr` hard-failure exit; `docs/api-conventions.md` documents the
  programming-error throw carve-out.

### Changed

- Release housekeeping: CMake `project(VERSION)` bumped to 1.8.0 before
  the tag, so the v1.8.0 tarball reports 1.8.0 — the "self-consistency
  resumes from the next tag" note attached to 1.7.0 is resolved, and the
  release commit carries the bump atomically this time.

## [1.7.0] - 2026-12-13

ASR prefill quality sprint (SPRINT-13): annotator ASR prefill word boundaries
now snap to energy valleys instead of pure character-count spreading. The
word-level alignment prototype (route A) was deferred by decision; the spike
doc carries the decision addendum.

### Added

- `oa::analysis::energyValleys` — smoothed per-frame energy local minima
  inside a time range (`ValleyOptions`: smoothing, depth ratio, minimum
  separation, cap), returned time-ordered. Heuristic boundary candidates,
  not an alignment guarantee.

### Changed

- Release housekeeping: CMake `project(VERSION)` bumped to 1.7.0 (the
  1.7.0 tag tarball itself predates this bump — a known inconsistency,
  self-consistency resumes with the next tag; `packaging/` templates
  carry the corrected anchors).
- Annotator `--asr` prefill now snaps internal word boundaries to energy
  valleys (0.15 s radius, order-preserving) instead of pure character-count
  spreading; word order, count, and first/last boundaries are unchanged
  (SPRINT-13, route B).

## [1.6.0] - 2026-12-13

Editor undo/redo sprint (SPRINT-12): the annotation editor can take things
back, plus release housekeeping and a forced-alignment research spike. All
additive — no existing signature changed.

### Added

- **gui**: annotation editor undo/redo — every committed edit (create / move /
  resize / delete) is recorded as an `EditRecord` and stacked (capped at 256);
  `Ctrl+Z` undo, `Ctrl+Y` redo. Inverse ops apply by value match; stale
  records are consumed without applying; a new commit clears the redo tail;
  `set_document` clears both stacks; selection clears after undo/redo, view
  state is not undoable. Public: `undo()` / `redo()` / `can_undo()` /
  `can_redo()` / `undo_depth()` / `redo_depth()`; keys
  `oa::gui::keys::kCtrlZ` (26) / `kCtrlY` (25). See `docs/gui.md`.
- **gui**: X11 pump Ctrl modifier — keysyms carrying `ControlMask` on a letter
  compress to their C0 code (`Ctrl+Z` → 26, `Ctrl+Y` → 25) in the unit-tested
  pure mapper, checked before the printable-range branch.
- **research**: forced-alignment spike (`research/spikes/forced-alignment.md`)
  — the shipped whisper-tiny ONNX decoder exposes only logits + KV cache, so
  token timestamps need an offline cross-attention re-export (whisperX-style);
  next-sprint prototype gated at 200 ms / 500 ms word-boundary error. Zero
  production code.

### Changed

- **release**: CMake `project(VERSION 1.5.0)`; `packaging/` templates
  (Homebrew formula, vcpkg portfile + `vcpkg.json`) aligned to the v1.5.0 tag
  tarball with freshly computed sha256 / sha512.

## [1.5.0] - 2026-12-13

Window-backend sprint (SPRINT-11): `oa::gui` grows a real X11 window, so the
annotation editor and the player become interactive. All additive — no
existing signature changed.

### Added

- **gui**: X11 window backend (`include/oa/gui/x11.hpp`,
  `src/x11_backend.cpp`) — `x11_available()` and
  `run_x11(app, title, width, height, on_tick)`. `libX11.so.6` is loaded at
  runtime via `dlopen` (zero link-time X11 dependency, no X11 types in any
  public header); `run_x11` owns the event loop on the calling thread:
  mouse press/release/motion → `MouseDown`/`MouseUp`/`MouseMove`, keysyms →
  ASCII through a unit-tested pure function (editor key contract: `Tab`,
  `Space`, `Delete`, `Backspace`, `Enter`, `Escape`, digits), `Expose` →
  focus + redraw, `ConfigureNotify` → surface resize, `WM_DELETE_WINDOW` →
  `request_quit()`. Headless / non-Linux → `NotImplemented` with a clear
  message; the live test branch soft-skips without a display.
- **gui**: `on_tick` hook on `run_x11` — runs on the event-loop thread at the
  top of every iteration; the sanctioned place to post timed messages, since
  `MessageQueue` is a lock-free FIFO owned by that thread.
- **samples**: `annotator --window` — interactive annotation editor session
  (drag-create/move/resize, keyboard flow, `--save`/`--export` as usual);
  `player --window` — wall-clock transport with a live waveform cursor,
  `Space` = play/pause, `on_tick`-posted `Timer` messages (~30 Hz). Both
  flags are mutually exclusive with `--demo` and fail gracefully (clear
  error + non-zero exit) when no display is available.

## [1.4.0] - 2026-12-13

Speech-annotation sprint (SPRINT-10): a built-in annotation data model, four
interchange formats, an editable GUI, and an end-to-end sample. All additive —
no existing signature changed.

### Added

- **annotation**: new `oa::annotation` module — a pure speech/audio annotation
  data model depending only on `core`: `Document` = audio info + ordered
  `Tier`s; `Tier` = name + kind (`Span` segment classification / `Speaker`
  turns / `Transcription` word-char tokens / `Point` markers) + ordered
  `LabelSet` + ordered `Interval` list (`[t0, t1)` seconds, zero length =
  point, overlaps legal). Queries (`intervals_at`, `spans_overlap`) and edits
  (`add/remove/move_interval`, sort-maintained) included.
- **annotation**: four exchange formats, all public specs or in-tree design,
  zero third-party code: **JSON v2** (native lossless source of truth,
  `save_json`/`load_json`), **TextGrid** (Praat long/short read, long write),
  **RTTM** (NIST speaker turns), **CTM** (NIST word timestamps); plus a
  compatibility *read* for the legacy v1 line format (migrated to a `Point`
  tier). Per-format lossy mappings documented in the headers; round-trip
  tests pin JSON/TextGrid exact and RTTM/CTM epsilon.
- **gui**: annotation editor — `TierLane` (per-tier lane: color blocks,
  drag-create / drag-move / edge-resize, click-select, gutter-click activate,
  playhead) and `AnnotationEditor` (waveform + lane stack + label palette +
  status line; keyboard flow `Tab` / `1`–`9` / `Del` / `Space` transport),
  fully headless-testable via injected messages and pixel assertions.
  `Container::remove()` added as the rebuild primitive.
- **samples**: `annotator` (group `gui`) — the end-to-end flow: WAV → VAD
  (`oa::analysis`) / ASR (`oa::asr`, soft-guarded like `player`'s audioio)
  pre-label → headless scripted editor session (`--demo --out frame.ppm`) →
  JSON/TextGrid/RTTM/CTM export (`--save` / `--export`, format by extension).
  ASR prefill distributes transcript words over VAD speech time,
  character-count weighted (correction aid; `oa::asr` has no token timestamps).

### Docs

- `docs/annotation.md` — model / formats / editor / sample guide.
- `research/decisions/annotation-formats.md` — survey (Praat, ELAN, Label
  Studio, CVAT, potato/labelit, stable-ts/MFA, NIST), options, and the
  license posture: ideas absorbed, zero code imported.

## [1.3.0] - 2026-12-13

GUI release: collects the work since v1.2.1 — the new `oa::gui` module, a
message-driven widget foundation with zero third-party dependencies, plus the
playable annotated `player` sample. All additive — no existing signature
changed — and the whisper-tiny transcript stays byte-identical.

### Added

- **gui**: new `oa::gui` module — a message-driven widget foundation with zero
  third-party dependencies (SPRINT-09). It absorbs GuiLite's *design ideas*
  (posted-message event loop, widget tree with virtual paint/hit-test, surface
  abstraction decoupling painting from window systems) as an in-tree
  implementation under OpenAudio conventions; no GuiLite code is used — see
  `docs/gui.md` for the credit note. Ships: headless `RasterSurface` (RGBA,
  pixel-assertable) behind a `Surface` abstraction, `Message`/`MessageQueue`,
  `Widget`/`Container` (absolute coordinates, clip stack, capture-first mouse
  routing), a built-in 5×7 font with `Label`/`Button`/`Slider`/`StackContainer`,
  `WaveformView` (per-column peak envelope + playhead cursor),
  `AnnotationLayer` (click-to-add / near-click-to-remove markers) with v1
  line-format persistence (`save_annotations` / `load_annotations`), and the
  `App` runtime (deterministic `step()` = one dispatch round + one repaint;
  `run()` drains). New `player` sample (`samples/player/audio_player.cpp`,
  group `gui`): WAV → waveform + annotations + transport, wired to
  `audioio::AudioPlayer` on a best-effort basis (wall-clock playhead estimate,
  chunk-boundary pause/seek; the device is soft-skipped when unavailable, and
  `audioio` is an optional link — the sample builds without it). The default
  `OPENAUDIO_BUILD_LIST` now includes `gui`.

## [1.2.1] - 2026-12-13

Collects the work since v1.2.0: cross-call ASR session reuse (`Recognizer`),
an opt-in decoder KV-cache, and a Bluestein chirp-z DFT for non-power-of-two
sizes ≥ 128. All additive — no existing signature changed — and the
whisper-tiny transcript stays byte-identical.

### Added

- **asr**: explicit `Recognizer` type for cross-call session reuse (SPRINT-07).
  `Recognizer::create(Options)` loads the whisper encoder/decoder ONNX sessions
  and the BPE tokenizer once (~310 ms on the test machine); `transcribe(AudioBuffer)`
  then reuses the loaded model for every call, so repeated ASR skips the one-time
  model load. The one-shot `asr::transcribe` is now a thin wrapper over
  `Recognizer` and is behaviour-identical (pinned by the existing test). Additive
  public API — no existing signature changed; `Recognizer` is move-only with a
  public default ctor so it fits `StatusOr<Recognizer>`, and a pimpl keeps
  `dnn`/ORT types out of the public header. See
  `research/decisions/dnn-real-models.md`.
- **asr**: opt-in decoder KV-cache (`Options.kv_cache`). When set, the
  `Recognizer` also loads `decoder_with_past_model.onnx` and decodes one token
  at a time, reusing cached self/cross-attention key/values instead of
  re-running the whole prefix each step. The transcript is byte-identical to the
  default full-prefix decode (pinned by the test). Default `false` keeps the
  one-shot path's behaviour and latency unchanged, so the extra decoder load is
  only paid when the caller opts in.

### Performance

- **asr**: repeated-call ASR now amortizes the one-time model load. The
  `transcribe_wav` sample reports load time separately from transcribe time
  (load ~314 ms one-time; transcribe ~677 ms on the CC0 clip), so a second and
  later `transcribe` on the same `Recognizer` runs at decode-only cost —
  ~1.0 s → ~0.68 s per call on the test machine. The opt-in KV-cache
  (`Options.kv_cache`) is projected to take repeated calls further toward
  ~0.45 s by decoding one token at a time with cached attention key/values;
  measured on the 30 s clip the end-to-end transcribe is ~1.65× faster
  (same-process, machine-dependent).
- **dsp**: `dft_magnitude` gains a Bluestein chirp-z path for non-power-of-two
  sizes ≥ 128, replacing the O(n²) naive DFT with two length-`L` complex FFTs
  (`L` = next power of two ≥ 2n−1), i.e. O(n log n). Whisper's frontend uses
  `n_fft=400`, so this accelerates the ASR log-mel preprocess: back-to-back on
  the test machine the 400-point magnitude DFT is ~7.5× faster than the naive
  form (~4× at n=200, ~14× at n=800), with output bit-identical to the naive DFT
  and the whisper transcript unchanged. Power-of-two sizes keep the `RealFft`
  path and sizes < 128 keep the naive loop, so the `n_fft=100` golden case is
  untouched.

## [1.2.0] - 2026-12-13

ASR release: `asr::transcribe` is implemented end-to-end — whisper-tiny now
transcribes through `oa::dnn` (log-mel frontend, encoder/decoder inference,
BPE tokenization, greedy decoding), demonstrated by a `transcribe_wav` sample
and pinned by a test on the CC0 clip. The whisper frontend's non-power-of-two
DFT gets a cached twiddle table, cutting preprocessing ~12× and end-to-end
transcribe ~3.5×. The public API grew additively — `dnn::Tensor` gained an
int64 dtype for decoder token ids — and no existing signature changed.

### Added

- **dnn / asr**: whisper-tiny integration (SPRINT-04). Extended `dnn::Tensor`
  with `DataType::Int64` support for decoder `input_ids`; updated
  `ort_backend.cpp` to handle int64 inputs/outputs. Implemented
  `asr::transcribe` end-to-end through `oa::dnn`: whisper log-mel
  preprocessing (Slaney mel filterbank, `log10`, dynamic-range normalization),
  encoder/decoder inference, BPE tokenizer, and greedy decoding with
  `begin_suppress_tokens`. On the CC0 test clip whisper-tiny now transcribes
  exactly. A `transcribe_wav` sample (`samples/asr`) demonstrates the same
  end-to-end flow. Test harness and sample skip / report clearly when the
  model bundle is absent (see `research/decisions/dnn-real-models.md` for
  full findings).

### Fixed

- **dnn**: CMake `target_link_directories` changed from PRIVATE to PUBLIC so
  downstream targets (samples, tests) inherit the ORT library search path.
- **tests**: the SIMD-vs-scalar ACF check no longer demands bit-identity.
  The `OA_DISABLE_SIMD=1` fallback is still compiled with `-O3` and
  auto-vectorised by the compiler, and on GitHub `ubuntu-latest`
  (GNU 15.2.0) it rounds ~1 ULP apart from the explicit AVX2 butterfly
  kernel — although both match an independent O(n²) DFT reference to
  ~1e-15. Bit-identity across two independently compiled floating-point
  paths is not portable, so the check now asserts a tight relative
  tolerance (1e-12, normalised by lag-0 energy) between dispatch paths and
  keeps the DFT-reference correctness gate (1e-8). Library code unchanged.

### Performance

- **dsp**: the non-power-of-two DFT magnitude path (`internal::dft_magnitude`,
  the `dsp::stft` fallback for `n_fft` values `RealFft` cannot handle — e.g.
  whisper's `n_fft=400` frontend) now uses a cached twiddle table instead of
  recomputing a `cos`/`sin` pair for every `(k, t)` sample. Transcendental work
  drops from O(n²) to O(n) per frame; results differ only by float rounding, so
  the golden `kStftC` case (this path) passes within its existing tolerance with
  no regeneration and the whisper-tiny transcript is byte-identical.
  Back-to-back A/B on the ASR sample: preprocessing ~2776 ms → ~232 ms (~12×),
  end-to-end transcribe ~3671 ms → ~1055 ms (~3.5×). See
  `research/decisions/dnn-real-models.md`.

## [1.1.0] - 2026-12-12

Performance release: completes the runtime-dispatched AVX2 sweep started
in 1.0.1 — real-FFT butterflies and mel apply join FIR and the FFT
magnitude loop, all behind the same `OA_DISABLE_SIMD=1` scalar fallback.
No public API signature changed. The ACF inverse kernels were measured
neutral and stay scalar (measured losers stay — see entry).

### Performance

- **dsp / features**: the SIMD sweep is complete — the last three scalar
  hot paths now run on runtime-dispatched AVX2 with the same scalar
  fallback (`OA_DISABLE_SIMD=1`). The real-FFT butterflies vectorise four
  lanes per step against per-stage twiddle tables (stages of length ≥ 8;
  the elementwise op order is unchanged, so SIMD and scalar output are
  bit-identical — pinned by a test). Mel's power row and band-matrix dot
  get the same four-lane treatment, also bit-identical. The ACF inverse's
  unpack/power kernels were written, measured neutral (0.95–1.02x) and
  dropped per "measured losers stay scalar" — the FFTs dominate that
  path; its unpack loop lost its runtime modulus instead (bit-identical,
  one `idiv` less per step).

  Bench, `oa_bench_dsp` on the 38.5 s clip — scalar vs SIMD, medians of
  five interleaved rounds (loadavg ~12; three later rounds discarded when
  an external load spike inflated everything, SIMD-free rows included):
  stft 8.73 → 7.08 ms (1.23x), melSpectrogram 9.85 → 8.28 ms (1.19x),
  mfcc 11.63 → 9.59 ms (1.21x), pitchF0 33.27 → 27.16 ms (1.23x), istft
  12.40 → 11.42 ms (1.09x); resample and biquad unchanged (no SIMD
  there). In-process A/B with `OA_DISABLE_SIMD` toggled between timing
  runs agrees on direction: stft 1.2–1.4x, ACF 1.36–1.67x, pitchF0
  1.15–1.28x, mel apply 1.09x in isolation. Non-x86 SIMD (SSE/NEON)
  stays out of scope — the contract is AVX2 + scalar fallback.

## [1.0.1] - 2026-12-12

First release on top of the 1.0.0 API freeze; no public API signature
changed. Collects the work merged since 1.0.0 — full-range `time_stretch`
transient protection, highgui palette PNG and an X11 `imshow` backend, an
optional ONNX Runtime dnn backend, runtime-dispatched AVX2 dsp kernels, and
opencv_bridge A/V alignment helpers.

### Added

- **highgui**: `imwrite` now emits palette PNGs (color type 3 with a `PLTE`
  chunk) when the image has at most 256 colours, storing one index byte per
  pixel instead of three. The indexed stream is only used when it (plus the
  palette chunk) beats the truecolor one, so tiny or high-color images keep
  the old path. The gallery shrinks without a pixel changing: mel 66 KB →
  47 KB, music spectrogram 65 KB → 45 KB, chirp 14 KB → 9 KB.

- **highgui**: `imshow` / `waitKey` have a Linux backend. Xlib is loaded with
  `dlopen` (no link-time dependency; the default build stays X11-free),
  windows are reused by name, `waitKey` pumps events for the requested
  delay and returns the X keysym (or -1), and a missing display reports
  `NotImplemented` so headless CI and the macOS/Windows builds soft-skip.
  See `research/decisions/imshow-backend.md`.

- **dnn**: ONNX Runtime backend behind `-DWITH_ONNXRUNTIME=ON` and
  `ONNXRUNTIME_ROOT=<extracted ORT release>`, so `Session` loads and runs
  ONNX models instead of only the null backend. ORT types stay in a private
  `.cpp`; the default build is unchanged. Tests pin a 1x3 identity model
  (`samples/testdata/models/identity.onnx`) round-trip.

- **dsp**: runtime-dispatched AVX2 kernels with a scalar fallback: mono FIR
  (`apply_fir`, four samples per step, double accumulation) and the real-FFT
  magnitude loop. Detection is cached; `OA_DISABLE_SIMD=1` forces the scalar
  path (the test compares both). Bench on the 38.5 s clip: stft 7.53 → 7.22
  ms, mel 8.57 → 8.35 ms. FFT butterflies, the ACF inverse and mel apply are
  still scalar (see ROADMAP).

- **dsp**: `time_stretch` protects transients across the whole rate range.
  Slow-down: an energy-onset detector locks the natural continuation and the
  analysis position never rewinds into an already-played attack, so deep
  slow-downs no longer repeat a transient. Speed-up: a transient-aware
  window switch slides each analysis window so attacks sit mid-window instead
  of being diluted at an overlap-add edge. Clean to 0.25x~3x — click trains
  keep all six attacks sharp and evenly spaced at 0.25x and 2x, a 220+330 Hz
  pair keeps both partials at 0.25x/3x, exact length/pitch/level holds across
  0.25-6x, and a real-music integration test (goldberg aria, 44.1 kHz stereo)
  preserves level and spectral centroid at 0.25x/3x; `pitch_shift` is
  spot-checked at ±2 octaves. See `research/decisions/time-stretch.md`.

- **opencv_bridge**: A/V alignment primitives — `frame_to_sample` /
  `sample_to_frame` / `frame_to_microseconds` and `audio_slice_for_frames`
  (the audio span covering a run of video frames, clamped and channel-safe),
  with 29.97 fps and out-of-range tests.

## [1.0.0] - 2026-12-12

First stable release: the public API is frozen for 1.x. No library code
changed between 0.9.0 and this tag — 0.9.0 carried the last of the
pre-freeze work; 1.0.0 is the commitment.

### Stability

- The C++ public API under `modules/*/include/oa/**` follows semver from
  here: additive within 1.x, breaking changes only at 2.0.
- The C ABI is version 1 — `OA_CAPI_ABI_VERSION`, `OA_CAPI_ABI_AT_LEAST(n)`
  and `oa_abi_version()` — and grows append-only through the options
  structs.
- The semantics downstreams rely on (errors, units, sample-rate/channel
  propagation, framing, determinism, naming, header hygiene) are collected
  in `docs/api-conventions.md`.

### Packaging & CI

- `examples/consumer` pins the `FetchContent` / `find_package` consumption
  flow end to end.
- `packaging/vcpkg` and `packaging/homebrew` now target the `v1.0.0`
  archive; the REF/SHA512/sha256 are filled from it and the ports
  submitted upstream.
- CI covers Linux (default, `WITH_OPENCV`, ASan+UBSan, benchmark) plus
  macOS and Windows build-test jobs.

## [0.9.0] - 2026-12-12

### Added

- **analysis**: `vadSpectral` — VAD on level plus spectral periodicity (the normalized autocorrelation peak, read through the FFT); the gate sits on the noise floor read from the quietest frames and a frame must also be periodic, so loud noise-like frames are rejected. `estimateSnr` — blind SNR from the spread of short-time frame levels. `nonsilentSegments` — spans within `top_db` of the loudest frame. `detectOnsets` — onset times from peaks of the per-band level rise in the log-power mel spectrogram (mel pooling keeps a steady tone steady; a rising-level rule keeps decays and window-truncated file ends silent). `speechSegments` overload for `vadSpectral` results. `analyze_speech` demo covers all four.
- **dsp**: per-channel transforms — `stft_channels` / `stft_complex_channels` return one spectrogram per input channel (no downmix; each entry is what the mono transform gives for that channel alone) and `istft_channels` inverts them to an interleaved multichannel buffer. The batch transforms now share one "padded mono → spectrum" kernel; the mono output is unchanged (golden-pinned). See `research/decisions/multichannel-stft.md`.
- **dsp**: `griffin_lim` — Griffin-Lim resynthesis from a magnitude spectrogram (phase discarded), deterministic for a given seed; `griffin_lim_demo` writes the 0- and 32-iteration results and a band-limited rebuild for listening.
- **dsp**: `time_stretch` (WSOLA — change duration without moving pitch; rate 1 returns the input bit for bit, multichannel keeps one timing) and `pitch_shift` (duration-preserving, ±1.4 cents on a synthetic 20-partial tone). The phase vocoder was prototyped first and lost on timbre and on polyphonic material — `research/decisions/time-stretch.md`, prototype in `research/spikes/`. `time_stretch_demo` writes slowed / sped-up / pitch-shifted speech for listening.
- **highgui**: PNG files written by `imwrite` are deflate-compressed, by an in-tree encoder (`modules/highgui/src/deflate.cpp`: LZ77 with lazy matching, dynamic Huffman blocks, zlib-wrapped). Each image is encoded under two whole-image scanline filter strategies — unfiltered, and per-row smallest-sum — and the smaller stream is kept; choosing per row with the classic minimum-sum rule left colormap images 13 % larger. `oa_mel.png`: 692 KB → 61 KB; 640x360 encodes in ~10 ms; the stream of a large image is split into 1 MiB IDAT chunks. `research/decisions/png-filter-selection.md`.
- **highgui**: `render_gallery` sample renders the front-page gallery — speech waveform, dB spectrograms of music and a chirp, a log-mel of speech — from the CC0 fixtures through the in-tree PNG writer into `docs/images/`; the README embeds the images and links the playable source audio.
- **bindings/python**: the ctypes package now covers the whole C API surface — buffer ops (`add` / `mix_weighted` / `concat` / `reverse` / `pad` / `clip` / `normalize_peak` / `normalize_rms` / `quantize` / `convert_channels` / `swap_stereo`), `stft` / `stft_complex` / `istft` with copy or zero-copy results, the `StftStream` / `IstftStream` handles, `write_wav`, `create_audio` and `speech_segments(vad)` (the VAD result keeps its C buffers alive, so segments run on the original C arrays instead of a placeholder). The smoke example now asserts values — ops peaks, stream == batch frame counts, a written tone read back within half a 16-bit step.
- **capi**: the features breadth reaches the C API and the Python bindings — `oa_mfcc`, the per-frame descriptors (`oa_spectral_centroid` / `bandwidth` / `rolloff` / `flatness` / `flux`), `oa_delta`, `oa_fbank_from_spectrogram`, `oa_power_to_db` / `oa_db_to_power`, `oa_cmvn`, and the mel options extended (append-only ABI) with `win_length` / `window` / `center` / `fmin` / `fmax` / `power`. C-tested (MFCC shape and finiteness, a 440 Hz tone's centroid landing near 440, rolloff percent validation, delta/fbank shapes, dB round trip, CMVN per-bin means) and value-checked through the smoke example.
- **capi**: the dsp breadth reaches the C API and the Python bindings — RBJ biquad designs + `oa_apply_biquad` / `oa_apply_fir` / `oa_fft_convolve`, per-channel `oa_stft_channels` / `oa_stft_complex_channels` / `oa_istft_channels`, `oa_griffin_lim`, WSOLA `oa_time_stretch` / `oa_pitch_shift`, `oa_audio_clone`, `oa_set_num_threads` / `oa_get_num_threads` and `oa_write_wav_bits` (16/24/32). C-tested (design validity, a 4th-order 200 Hz lowpass killing a 440 Hz tone, FIR == FFT-convolve, stereo round trip, Griffin-Lim magnitude convergence, rate-2 halving, rate-1 bit identity, pitch-shift length, clone independence, 24-bit write error below half a step) and value-checked through the smoke example.
- **capi**: the analysis breadth entries reach the C API and the Python bindings — `oa_vad_spectral` (+ `oa_speech_segments_spectral`), `oa_estimate_snr`, `oa_nonsilent_segments` and `oa_detect_onsets`, each with its options struct and default fillers; C-tested on a click train in silence (known answers by construction) and value-checked through the smoke example.

### Fixed

- **bindings/python**: `Audio.data()` built its "zero-copy" view over the `oa_audio*` handle — the `struct oa_audio { AudioBuffer buffer; }` wrapper — instead of the sample storage `oa_audio_data()` points at. Reads returned pointer bytes reinterpreted as floats and writes corrupted the buffer's own metadata (the next C call on that handle failed or crashed). It had gone unnoticed because every consumer only measured the view's length. The view now goes through the C accessor; the smoke example reads values.

- **core**: `parallel_for` had two accounting races, either of which could hang the caller forever (seen once as a one-off `oa_test_dsp` hang under ASan+UBSan). The chunk count was incremented *after* enqueue, so a worker snatching the only chunk inside that window dropped `pending` one short and nobody ever signalled the caller; and the count was decremented *before* `done_cv.notify_all()`, letting the caller return — and destroy the frame's sync objects — while a worker was still inside glibc's broadcast, which futex-waits for a waiter group to drain on a cv that no longer exists. Counting now precedes enqueue, and the notify precedes the decrement (the notify is a worker's last touch of the frame), so the caller can only observe completion after every worker has left. A 20 000-call stress test on single- and few-chunk calls pins both in `test_core`.
- **highgui**: `renderSpectrogram` maps amplitude spectrograms on a dB scale (80 dB below the peak) instead of a linear min-max stretch, which spent nearly the whole colormap on the low-energy floor and hid harmonic structure; the colormap ramp now starts near-black instead of pure blue, so silence no longer floods the plot. `renderMel` keeps the linear path (its input is already log-compressed).
- **dsp**: `real_autocorrelation` left the previous call's samples in the zero-padding of its shared workspace when a smaller `n` followed a larger one (e.g. `pitchF0` at `frame_length` 640 then 512), turning the linear correlation circular.

### Tests

- ACF against a direct O(n²) reference after a longer call; `pitchF0` with a shorter frame after a longer one; equal-energy periodic-vs-noise VAD discrimination; click-train onset timing; per-channel STFT entries bit-identical to the single-channel transform, stereo round trip; Griffin-Lim monotone spectral convergence and seed determinism; rate-1 identity, exact output lengths, F0 invariance and real-segment placement for the time stretch, pitch-shift accuracy, input-shorter-than-window handling; 4-thread == serial; 4-thread == serial bit-equality for the new analysis entry points.
- PNG through an independent reader written for the purpose (chunks, CRCs, a full inflate, all five scanline filters) on gradients, repeated rows, a flat image, noise, 1x1, 70 000 rows and a rendered spectrogram, with size bounds; the deflate encoder driven directly — one input in pieces of 1 byte to 150 KB must give the stream of the whole input, across more than two blocks and nine match windows; size checks on the dB-scale `renderSpectrogram` path.

## [0.8.0] - 2026-12-12

### Performance

- **dsp**: radix-2 real FFT replaces the naive O(n²) DFT for power-of-two sizes (naive DFT stays as the fallback); transforms write straight into the output rows; stft runs ~580× faster on the 38.5 s reference clip.
- **analysis**: `pitchF0` uses FFT-based autocorrelation (~4×); VAD frames run in parallel.
- **features**: sparse mel filterbank (bit-identical numerics, ~an order of magnitude less work); precomputed MFCC DCT table.
- **core**: `oa::parallel_for` / `oa::setNumThreads` over a persistent worker pool (spawn once, reuse). Default remains 1 thread with bit-for-bit deterministic output (locked by tests).

### Added

- **dsp**: `StftStream` (incremental STFT, batch-identical), `stft_complex` / `istft` / `IstftStream` (invertible spectral processing), anti-aliased polyphase sinc resampler (was linear interpolation), `real_autocorrelation`, `mix_to_mono_into`, filter family (RBJ biquads, `apply_fir`, `fft_convolve`), shared mono downmix.
- **core**: buffer ops — `add` / `mix_weighted` / `concat` / `reverse` / `pad` / `clip` / `normalize_peak` / `normalize_rms` / `quantize` — and channel transforms (`split_channels` / `merge_channels` / `convert_channels` / `swap_stereo`). `AudioBuffer` copies now share storage (cv::Mat semantics); `view_shared()` gives zero-copy ROIs; `clone()` / `view()` stay deep copies.
- **features**: spectral descriptors (centroid/bandwidth/rolloff/flatness/flux), `delta`, ASR frontend helpers (linear `fbankFromSpectrogram`, `power_to_db` / `db_to_power`, `cmvn`).
- **audiocodecs**: 24-bit PCM and `WAVE_FORMAT_EXTENSIBLE` (SubFormat GUID) read, 24-bit write, streaming `read()` (large files no longer load twice into memory).
- **highgui**: PNG writer for `imwrite` (in-tree stored-deflate, standard-compliant; PPM retained); 256-level color LUT for spectrogram rendering.
- **capi**: `oa_audio_resample`, `oa_pitch_f0`, buffer ops (`oa_ops_*`), `oa_stft` / `oa_stft_complex` / `oa_istft` and the `oa_stft_stream` / `oa_istft_stream` handles.
- **bindings/python**: zero-copy `Audio.data()` / `Mel(copy=False).data_view()`; `resample()` / `pitch_f0()`; bulk copies instead of per-sample reads.
- **bench**: `bench/oa_bench_dsp` harness (`-DBUILD_OA_BENCH=ON`).
- **ci**: ASan+UBSan job; observational benchmark job (artifact + step summary).
- **install**: `cmake --install` + `find_package(OpenAudio)` with `OpenAudio::<module>` targets.

### Changed

- **build**: `CMAKE_BUILD_TYPE` defaults to `Release` (was empty = -O0); `-Wall -Wextra` on GCC/Clang (zero warnings).
- **core**: copying an `AudioBuffer` now shares storage instead of deep-copying — use `clone()` where an independent buffer is needed.
- **cmake**: dead `WITH_MUFFT` option removed.

### Fixed

- **dsp**: `IstftStream` window shrink (ASan), empty-stream flush, missing `n_bins` metadata on emitted spectrograms.
- **dsp**: sinc resampler values preserved while removing the per-tap bounds check (three-range split).

### Tests

- Golden numerical baselines against an independent numpy reference (`oa_test_golden` + `gen_golden.py`), including 4-thread == serial bit-equality; streaming/batch equality; PNG roundtrip decode; WAV 24-bit/EXTENSIBLE; filter transfer-function checks; resampler alias-rejection; AudioCapture (soft-skip headless).

## [0.7.0] - 2026-12-06

### Added

- **CI**: GitHub Actions (default build/test + Python smoke; optional `WITH_OPENCV` job).
- **capi**: `oa_vad_energy` / `oa_speech_segments` (`oa_analysis.h`); default BUILD_LIST includes `analysis`.
- **bindings/python**: stdlib ctypes package + `examples/smoke_wav_mel.py` (load shared `liboa_capi`).
- **OPENAUDIO_CAPI_SHARED** (default ON) for language bindings.
- Docs: [`docs/capi.md`](docs/capi.md).

## [0.6.0] - 2026-12-06

### Added

- **capi**: C ABI skeleton (`#include <oa/capi/oa.h>`) — `oa_audio`, WAV read/write, Mel; sample `hello_c` and `test_capi`.
- **opencv_bridge** (optional `-DWITH_OPENCV=ON`): `Image` / `Spectrogram` / `AudioBuffer` ↔ `cv::Mat` (not in default build or `oa/oa.hpp`).
- **onekey_start.sh**: interactive / CLI menu for check, deps, configure, build, test, samples.

### Changed

- Default `OPENAUDIO_BUILD_LIST` includes `capi`.
- Docs/AGENTS: `AudioBuffer` is the core PCM type; OpenCV Mat interop is optional only.

## [0.5.6] - 2026-12-06

### Changed

- **core**: document `AudioBuffer::view` as a deep-copied slice (matches implementation).
- **repo**: tidy `.gitignore` (build / artifacts / IDE / secrets).

### Fixed

- **audioio**: `AudioPlayer` / `AudioCapture` move-assign now releases the previous device before taking ownership.
- **audioio**: `play(..., block=false)` runs on a detached thread that owns the player through drain (no longer ignores `block`).
- **audioio/ALSA**: bound write recover/`prepare` retries; return errors on zero-frame writes instead of silent OK.
- **audioio/WASAPI**: `CoUninitialize` only when this thread owned an `S_OK` COM init; capture keeps unread packet samples in a pending buffer.
- **audioio/CoreAudio**: capture AudioQueue callback uses non-blocking ring `try_write` (no wait on realtime thread).
- **features**: `melFromSpectrogram` rejects spectrograms whose `n_bins` does not match `n_fft/2+1`.

## [0.5.5] - 2026-12-06

### Changed

- Single version source: generate `oa/core/version.hpp` from CMake `project(... VERSION ...)`.
- Highgui sample writes PPM artifacts beside the executable (not the repo root).

## [0.5.4] - 2026-12-06

### Changed

- Move media fixtures to `samples/testdata/` shared by samples and tests (`OA_TESTDATA_DIR`).
