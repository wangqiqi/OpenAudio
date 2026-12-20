# ROADMAP

OpenAudio mirrors OpenCV's engineering model (modules + `BUILD_LIST` + core
types + highgui) for speech/audio. This file lays out where the project goes
next. Versions are **themes, not dates**; items move between versions as
reality dictates.

Status reference point: **v1.8.1 released** — the API freeze is cut, and
v1.0.1 through v1.8.1 have shipped on top of it. v1.8.1 (2026-12-13) is a
research/docs-only close-out on top of v1.8.0's unified release: the
forced-alignment route A question is adjudicated (SPRINT-16) — route A3
stands (the whisper-tiny_timestamped bundle exposes cross-attentions
in-graph, no torch needed), but the zero-torch prototype measures
**201.8 ms** overall word-start MAE against two CC0 goldens, inside the
frozen 200–500 ms no-production band; route B (character spreading +
energy-valley snapping) stays the only in-tree alignment path. No code
changes: no public API, build option, or behaviour delta from v1.8.0.
**2026-12-19 update (SPRINT-21)**: first-pass production timestamps landed —
whisper timestamp tokens + character proportioning (route B's spreading
half) feed `Transcript.segments` / `Transcript.words`; energy-valley
snapping in the ASR path is TASK-280 (landed). Post-v1.8.1 sprints
(SPRINT-17~21) are merged on main and shipped in v1.9.0 (2026-12-20).
The CMake `project(VERSION)` bump still precedes the tag, so the tarball
is version-consistent. The v0.8 and v0.9 themes
(performance, streaming, primitives, runtime ergonomics), the v1.0
pre-freeze work, and the first v1.x exploration rounds (GUI widgets, X11
window backend, annotation model + editor, undo/redo, ASR prefill quality)
are all merged and tagged; see the landed lists below and the CHANGELOG.
Next stop: the re-triaged v1.x section — the next exploration round.

> 2026-12-13 systematic six-dimension review (docs/architecture/UI/data-layer/security):
> findings, triage, and the proposed batches live in
> [`docs/review-2026-12.md`](docs/review-2026-12.md). Signed off and executed: the
> First Batch (SPRINT-14) and the full P1 batch (SPRINT-15) plus selected P2 items
> shipped in v1.8.0; the unpicked P2/long-term pool and the open fuzz-investment
> call remain tracked there.

---

## Principles (stable across versions)

1. **In-tree first.** Algorithms we can own stay in-tree; optional `WITH_*`
   vendors (MIT/public-domain only) are the escape hatch, never the default
   stack. No GPL/LGPL — hard rule.
2. **Deterministic by default.** `oa::setNumThreads(1)` semantics stay the
   default; parallel execution must reproduce serial output bit-for-bit
   (enforced by tests).
3. **Golden tests before refactors.** Numerical behavior is pinned by
   `tests/unit/test_golden.cpp`; deliberate behavior changes must regenerate
   values via `tests/unit/gen_golden.py` in the same PR.
4. **OpenCV-mirror where it pays.** Module layout, `BUILD_LIST`, core type
   design, `parallel_for`, config/export, samples — copy the shape, not the
   weight (no exceptions-based errors, no `InputArray` abstraction).
5. **Errors are `Status`/`StatusOr`;** public headers stay header-light and
   third-party-free.

---

## v0.8 — Performance & streaming (released as v0.8.0)

The post-v0.7 optimization wave; releasing it documents the new baseline.

- **dsp**: radix-2 real FFT (`RealFft`), `real_autocorrelation`,
  `StftStream` (incremental STFT, batch-identical), anti-aliased polyphase
  sinc resampler, `mix_to_mono_into`, row-direct STFT output,
  `stft_complex` / `istft` (overlap-add inverse via `ComplexSpectrogram`),
  streaming inverse (`IstftStream`), filter family (RBJ biquads,
  `apply_fir`, `fft_convolve`).
- **features**: sparse mel filterbank, reusable `MelFilterbank`,
  `MelOptions` window/center passthrough, tabulated MFCC DCT, spectral
  descriptors (centroid/bandwidth/rolloff/flatness/flux) + `delta`, ASR
  frontend helpers (linear `fbankFromSpectrogram`, `power_to_db` /
  `db_to_power`, `cmvn`).
- **analysis**: pitchF0 on FFT-ACF; parallel VAD frames.
- **core**: `oa::parallel_for` / `oa::setNumThreads` (default serial) over
  a persistent worker pool; Mat-style shared-storage `AudioBuffer`
  (`view_shared`, copies alias, `clone()` deep-copies); buffer ops —
  `add` / `mix_weighted` / `concat` / `reverse` / `pad` / `clip` /
  `normalize_peak` / `normalize_rms` / `quantize` and the channel family
  (`split_channels` / `merge_channels` / `convert_channels` /
  `swap_stereo`).
- **audiocodecs**: 24-bit PCM + `WAVE_FORMAT_EXTENSIBLE` read, streaming
  `read()`, 24-bit write; multi-format dispatch (extension first, magic
  sniffing fallback) with MP3 (vendored dr_mp3, public domain) and
  OGG Vorbis (vendored stb_vorbis, PD/MIT) decode in the default build;
  FLAC decode/encode behind `WITH_FLAC` (libFLAC, BSD-3) and Opus
  decode/encode behind `WITH_OPUS` (libopus, BSD-3, in-tree minimal Ogg
  mux/demux); `EncodeParams` gains `opus_bitrate_kbps`;
  `scripts/verify_optional_codec.py` fail-closed checks for the
  optional stacks.
- **highgui**: PNG writer for `imwrite` (in-tree, stored-deflate — no
  third-party code), color LUT, PPM retained.
- **audioio**: `AudioCapture` ALSA capture verified on a real device
  (soft-skip in CI when headless).
- **build/CI**: Release default, `-Wall -Wextra`, `install()` +
  `find_package(OpenAudio)`, ASan+UBSan CI job, observational benchmark
  job (artifact + step summary), `BUILD_OA_BENCH` harness
  (`bench/oa_bench_dsp`).
- **bindings/capi**: zero-copy `Audio.data()` / `Mel(copy=False)` views;
  C API `oa_audio_resample`, `oa_pitch_f0`, buffer ops (`oa_ops_*`),
  `oa_stft` / `oa_stft_complex` / `oa_istft` and the
  `oa_stft_stream` / `oa_istft_stream` handles (+ ctypes `resample` /
  `pitch_f0`).
- Reference numbers (38.5 s 16 kHz mono clip, Release): `stft` 8 ms,
  `melSpectrogram` 8.6 ms, `pitchF0` 31 ms serial / 8.5 ms @4 threads,
  `resample` 7.2 ms, `istft` 10.5 ms — roughly **4600× realtime** per
  stage, serial (see `bench/oa_bench_dsp`).

---

## v0.9 — Runtime & ergonomics (fully landed)

All v0.9 items are merged — details in the CHANGELOG 0.9.0 section. The
one leftover (ctypes coverage of the new handles) has since landed — see
the bindings note under v1.x.

## v1.0 — API freeze (released as v1.0.0)

Theme: make downstreams able to commit. All five items are in place and
the tag is cut; the follow-up — filling the vcpkg/Homebrew checksums and
submitting the ports upstream — is recorded as done in the 1.0.0
CHANGELOG, and the templates track the current release archive (v1.8.1,
refreshed 2026-12-13).

- ~~Full public-API audit~~ **Done**: `docs/api-conventions.md` collects
  the semantics (errors, units, sample-rate/channel propagation, framing,
  determinism, naming, header hygiene) with a per-header index of the
  public surface; a missing-comment sweep left one gap, now closed.
- ~~Cross-platform CI~~ **Done — live**: nine jobs per push — Linux
  (default build + Python smoke, `WITH_OPENCV`, ASan+UBSan, TSan, MSan
  (with an MSan-instrumented libc++ built in-job — the runner's
  prebuilt libstdc++ is uninstrumented), WITH_ONNXRUNTIME, benchmark),
  macOS (CoreAudio backend compiles;
  device test soft-skips headless)
  and Windows (MSVC). The toolchain friction flagged at drafting was
  tuned through the v1.0.0 → v1.1.0 releases.
- ~~Packaging~~: `examples/consumer` verifies the `FetchContent` /
  `find_package` flow end to end (and flushed out the CMAKE_SOURCE_DIR
  anchoring that broke subproject consumption — fixed); vcpkg and Homebrew
  templates under `packaging/` track the current release archive (REF/
  sha256 filled per release — v1.8.1 as of 2026-12-13); the ports were
  submitted upstream (CHANGELOG 1.0.0).
- ~~`capi` ABI versioning~~ **Done**: `OA_CAPI_ABI_VERSION` (currently 1),
  `OA_CAPI_ABI_AT_LEAST(n)`, `oa_abi_version()` at runtime; append-only
  contract documented in the status header and docs/capi.md.
- ~~Documented performance budgets~~ **Done**: `oa_bench_dsp` prints the
  ceiling next to every measurement; rows past it come out as OVER and the
  CI benchmark job surfaces them as step-summary warnings (not a gate).

## v1.x — Exploration (re-triaged after v1.1.0)

The first exploration round is cleared and folded above; the candidates
below are the next round. Nothing here is scheduled; small items may be
pulled forward opportunistically.

**Landed — first exploration round (through v1.1.0)**

Version attribution per the CHANGELOG; details live there and in the cited
decision docs, not here.

*v0.9.0 (pulled forward pre-freeze):*

- **C API surface** — filter family, spectral descriptors + `delta`,
  `fbank` / `power_to_db` / `cmvn` / MFCC, thread controls, `oa_audio_clone`,
  16/24/32-bit `oa_write_wav_bits`, mel options, multichannel
  `oa_stft_channels` / `oa_istft_channels`, `oa_griffin_lim`,
  `oa_time_stretch` / `oa_pitch_shift` — all C-tested with values, bound in
  ctypes. The deprecation-free core (`StftStream` increment API) stays
  C++-only and grows only as needed (CHANGELOG 0.9.0).
- **ctypes full coverage** — the whole C API surface including the stream
  handles, pinned by a value-asserting smoke; flushed out `Audio.data()`
  wrapping the handle instead of the sample storage (CHANGELOG 0.9.0,
  Added + Fixed).
- **`pitchF0` octave robustness** — resolved as a bug, not a tuning gap:
  `real_autocorrelation` leaked stale tail samples into its workspace
  (`bb619e1`). The ~103 Hz speaker now sits at 0.5-1 % octave errors at the
  default 640-frame window (0.2 % with 2048 — which would reject clips
  shorter than 128 ms, so the default stays; the long window is one
  `opt.frame_length` away) (CHANGELOG 0.9.0, Fixed).
- **`parallel_for` accounting races** — the one-off `oa_test_dsp`
  ASan+UBSan hang: chunk count incremented after enqueue, completion
  decremented before notify; both fixed, a 20 000-call stress test pins
  them (CHANGELOG 0.9.0, Fixed — full mechanism write-up there).

*v1.0.1:*

- **Palette PNGs** — `imwrite` emits a `PLTE` index stream at ≤256 colours,
  only when it beats truecolor; mel 66 KB → 47 KB, pixel-identical
  (CHANGELOG 1.0.1).
- **TSM beyond the safe range** — WSOLA transient lock across the whole
  slow-down side, monotonic analysis position, transient-aware window
  switching; clean to 0.25x~3x (goldberg integration test), `pitch_shift`
  spot-checked ±2 octaves. Base WSOLA landed in v0.9.0; the phase vocoder
  lost on timbre (`.growing/research/decisions/time-stretch.md`; CHANGELOG 0.9.0 +
  1.0.1).
- **First AVX2 kernels** — runtime-dispatched FIR and the FFT magnitude
  loop, scalar fallback via `OA_DISABLE_SIMD=1` (CHANGELOG 1.0.1).
- **`imshow` X11 backend** — Xlib via `dlopen`, headless reports
  `NotImplemented` (`.growing/research/decisions/imshow-backend.md`; CHANGELOG 1.0.1).
- **dnn ORT backend** — ONNX Runtime behind `WITH_ONNXRUNTIME` (private
  `.cpp`, never the default build); `Session` loads and runs ONNX models,
  pinned by a 1x3 identity-model test. **asr now runs whisper-tiny end-to-end
  (SPRINT-04) and the model families landed across SPRINT-17~21 (timestamps,
  silero VAD, sherpa zipformer offline + streaming, piper voices — see the
  SPRINT-17~21 highlights below)** (CHANGELOG 1.0.1 + 1.2.0 + 1.9.0).
- **opencv_bridge A/V sync** — `frame_to_sample` / `sample_to_frame` /
  `frame_to_microseconds` / `audio_slice_for_frames` (`sync.hpp`;
  CHANGELOG 1.0.1).

*v1.1.0:*

- **SIMD sweep completed** — real-FFT butterflies (per-stage twiddle
  tables) and mel apply join the runtime-dispatched AVX2, `OA_DISABLE_SIMD=1`
  still forces scalar everywhere. The ACF inverse unpack/power kernels were
  measured neutral (0.95–1.02x) and stay scalar — measured losers stay.
  Bench, 38.5 s clip (medians of five interleaved rounds): stft 1.23x,
  melSpectrogram 1.19x, mfcc 1.21x, pitchF0 1.23x (CHANGELOG 1.1.0).
  Dispatch paths agree within a tight relative tolerance (1e-12, with the
  DFT-reference correctness gate at 1e-8) — bit-identity across
  independently compiled FP paths is not portable (CHANGELOG 1.2.0).
  Non-x86 SIMD stays out of scope — the promise is AVX2 + scalar fallback.

**Next round — candidates (re-triaged 2026-12-12)**

Nothing from the first round is left dangling: everything else is landed
above; the dnn headline (asr) landed in SPRINT-04, its preprocess bottleneck
was cut in SPRINT-05, and the ASR session-reuse lever landed in SPRINT-07, so
what remains is the deferred vocoder and one piece of housekeeping.

- ~~**dnn real models — headline candidate.**~~ **Landed (SPRINT-04)**:
  asr runs whisper-tiny end-to-end through `oa::dnn` — ORT integration, Tensor
  int64 extension, whisper log-mel preprocessing, greedy decode, soft-skip
  test. On the CC0 clip whisper-tiny transcribes exactly. See
  `.growing/research/decisions/dnn-real-models.md` for full findings. TTS deferred
  (G2P/espeak-ng frontend is GPL/LGPL-class); generation recorded as finding
  (no small permissive ONNX candidate). **SPRINT-05**: the non-pow2 DFT
  preprocess bottleneck behind it was cut ~12× (twiddle-cached `dft_magnitude`),
  ~3.5× end-to-end (CHANGELOG 1.2.0).
- ~~**ASR inference latency — session reuse is the real lever.**~~ **Landed
  (SPRINT-07 + SPRINT-08)**: an explicit `asr::Recognizer` type (Option A) —
  `Recognizer::create` loads the whisper encoder/decoder ONNX sessions + BPE
  tokenizer once (~310 ms), and `transcribe(AudioBuffer)` reuses them, so
  repeated-call ASR amortizes the one-time model load (~1.0 s → ~0.68 s per call
  on the test machine). The one-shot `asr::transcribe` is now a thin wrapper over
  `Recognizer` (behaviour-identical, pinned by the existing test). **SPRINT-08**:
  the `decoder_with_past_model.onnx` KV-cache landed as opt-in
  (`Options.kv_cache`) — SPRINT-06 had found it a net loss standalone (a second
  decoder session's +~427 ms load outweighs the ~2.5×/step saving), so it only
  pays off on top of this session reuse; it is now an opt-in flag that decodes one
  token at a time with cached attention key/values (byte-identical transcript,
  pinned by the test). **SPRINT-09**: the Bluestein chirp-z DFT landed for
  non-power-of-two sizes ≥ 128 (O(n log n); whisper's `n_fft=400` magnitude DFT
  ~7.5× faster, transcript unchanged), while the matching `complex_from_mono`
  fallback remains deferred (`.growing/research/decisions/dnn-real-models.md`).
- **`oa::gui` — message-driven widget foundation + annotated player (landed,
  SPRINT-09, released in v1.3.0).** In-tree GUI absorbing GuiLite's design
  ideas (posted-message loop, widget tree, surface abstraction) with zero code
  reuse: headless-testable widgets (`Label`/`Button`/`Slider`/
  `StackContainer`/`WaveformView`/`AnnotationLayer`), the `App` runtime, v1
  annotation persistence, and a playable `player` sample wired to `audioio`
  (best-effort transport, wall-clock playhead, device soft-skip).
  **SPRINT-11 (v1.5.0 candidate): the window backend landed** — X11 via
  `dlopen` (`run_x11` event loop, keysym→ASCII, resize, WM close; headless →
  `NotImplemented`), plus `annotator --window` / `player --window`
  interactive sessions. See `docs/gui.md` and
  `.growing/research/decisions/gui-x11-backend.md`.
- **`oa::annotation` — built-in speech annotation (landed, SPRINT-10).**
  Pure data model (tiers: span / speaker / transcription / point; per-tier
  label sets) + four interchange formats (JSON v2 source of truth, Praat
  TextGrid, NIST RTTM, NIST CTM, plus a v1 line-format compat read), an
  editable `oa::gui` annotation editor (drag-create/move/resize, keyboard
  flow, headless pixel-tested), and the `annotator` sample wiring WAV →
  VAD/ASR pre-label → correction → export. Ideas from Praat/ELAN/Label
  Studio/CVAT/stable-ts absorbed, zero code imported — see
  `.growing/research/decisions/annotation-formats.md` and `docs/annotation.md`.
  **SPRINT-11**: the gui window backend landed, so the editor is interactive
  (`annotator --window`). **SPRINT-12**: editor undo/redo landed (`Ctrl+Z` /
  `Ctrl+Y`, command stacks — see `docs/gui.md`). **SPRINT-13**: ASR prefill
  word boundaries now snap to energy valleys
  (`oa::analysis::energyValleys`, route B). **SPRINT-16**: route A
  adjudicated — no production: the whisper-tiny_timestamped bundle exposes
  cross-attention outputs in-graph (A3 — no torch, no graph surgery), but
  the zero-torch prototype measured **201.8 ms** overall word-start MAE
  against two CC0 goldens (110 ms continuous / 294 ms pause-dense) —
  inside the frozen 200–500 ms no-production band, 1.8 ms above the line.
  Route B stays the only in-tree alignment path; a restart would point the
  same prototype at whisper-base/small (the spike doc's TASK-235 verdict).
- **Phase-locked vocoder second engine — deferred.** WSOLA is clean to
  0.25x~3x; a vocoder stays an option behind the same signature only if
  rates outside that range ever need to sound clean. The measured loss on
  timbre and polyphonic material is on record
  (`.growing/research/decisions/time-stretch.md`) — a second engine would have to
  beat that result, not repeat it.
- **Packaging ports follow-through — closed (SPRINT-18, 2026-12-13): all
  three copies pin v1.8.1.** CHANGELOG 1.0.0's "submitted upstream" is confirmed: the
  vcpkg port is an open (unmerged) PR `microsoft/vcpkg#55684` (branch
  `wangqiqi/vcpkg:add-openaudio`, head `4a8487f`), and the Homebrew
  formula lives at `wangqiqi/homebrew-tap/Formula/openaudio.rb`. Both upstream
  copies were bumped to **v1.8.1** in lockstep with the `packaging/`
  templates (url + sha256/sha512, end-to-end verified: remote heads ==
  local, PR head sha == pushed commit). The PR itself stays open for
  upstream maintainers — merging it is their call, not ours. The next
  lockstep bump rides the next release.
  Resolved: the tarball/CMake version inconsistency flagged at v1.7.0
  (review item S-13 — the tag froze a tree whose `project(VERSION)` was
  still 1.5.0) is closed as of v1.8.0 and holds at v1.8.1 — the bump
  precedes the tag and the tarball reports 1.8.1
  (`git show v1.8.1:CMakeLists.txt` self-checked at release time);
  tarball consistency is part of the release checklist.

*SPRINT-17 ~ SPRINT-21 (merged on main, shipped in v1.9.0 — see CHANGELOG
[1.9.0]):*

- **MSan CI job + gui polish (SPRINT-19)** — MemorySanitizer job
  (in-job instrumented libc++), `draw_help_overlay` key-help strip,
  waveform palette unification, X11 keysym Shift fix; libFuzzer spike
  archived maintainer-local.
- **Audio IO multi-format (SPRINT-20)** — MP3/OGG decode in the default
  build (vendored dr_mp3/stb_vorbis), FLAC/Opus decode+encode behind
  `WITH_FLAC`/`WITH_OPUS` (libFLAC 1.5.0 / libopus 1.5.2), two-level
  format dispatch, `scripts/verify_optional_codec.py`; details in the
  v1.x audiocodecs highlights above.
- **Model-family groundwork (SPRINT-21)** — `oa::dnn` bundle MANIFEST +
  license admission (`bundle.hpp`, default-reject allowlist), rank-0
  scalar tensors; `asr` word/segment timestamps (timestamp tokens +
  character proportioning); `oa::analysis` `NeuralVad` / `vadNeural`
  (silero-vad v5 via `oa::dnn`, external MIT bundle);
  `scripts/verify_real_models.py --suite whisper|silero-vad` real-model
  harness (pinned ORT 1.26.0); sherpa-onnx zipformer offline transducer
  bundles (MANIFEST-routed `architecture = sherpa-zipformer-transducer`,
  in-tree kaldi fbank + greedy decoder/joiner loop,
  `--suite sherpa-offline` against the Apache-2.0 bundle ground truth);
  `StreamingRecognizer` incremental decoding over streaming zipformer2
  bundles (`sherpa-zipformer-streaming`, chunked feed + partial/finish/
  reset, `--suite sherpa-stream`), backed by the new `oa::dnn`
  graph-introspection (`inputInfo`/`outputInfo`/`metadata`) and runtime
  backend registration APIs; `oa::tts` synthesis over piper voice bundles
  (`piper-vits-1`, zh_CN-chaowen-medium MIT + CC0 dataset, `--suite tts`):
  the phoneme-id layer plus the full `synthesize(text)` chain over the
  bundle lexicon (offline pypinyin generation, phrase-over-character
  multi-pronunciation disambiguation) and an in-tree G2P-lite with
  explicit out-of-vocabulary errors (decision D1 route (d)+(a));
  moonshine tiny-en as the fourth ASR family (merged cache-branch decoder,
  encoder cross-attention K/V harvested on the first step per SPIKE-281's
  gdb-verified root cause, `--suite moonshine` green).
- **Docs integrity sweep** — README/CHANGELOG/architecture/modules/
  building/api-conventions aligned with the shipped surface; dependency
  honesty (`OA_DEPS_asr` drops unused `features`); tts/generation
  stub-contract tests.

---

## Spikes (research before committing to a design)

| Question | Status / Options | Blocks |
|----------|------------------|--------|
| PNG encoder | **Resolved**: in-tree deflate encoder with two whole-image filter strategies (`highgui/deflate.cpp`, `.growing/research/decisions/png-filter-selection.md`); palette PNGs shipped in v1.0.1 | — |
| Thread pool vs fork-join | **Resolved**: persistent pool shipped; default serial, nested parallel degenerates gracefully | — |
| GUI backend for `imshow` | **Resolved**: X11 via `dlopen` (in-tree, no link dependency); headless reports `NotImplemented` — see `.growing/research/decisions/imshow-backend.md` | — |
| GUI window backend for `oa::gui` | **Resolved (SPRINT-11)**: private X11 backend in `modules/gui` (`run_x11` event loop, keysym→ASCII, `on_tick` timer hook, headless → `NotImplemented`); no code shared with highgui (different event models) — see `.growing/research/decisions/gui-x11-backend.md` | — |
| Multi-channel STFT | **Resolved**: per-channel `stft_channels` / `stft_complex_channels` / `istft_channels` (vector of spectra; mono path untouched) — see `.growing/research/decisions/multichannel-stft.md` | — |
| Time-stretch / pitch-shift | **Resolved**: WSOLA shipped as `time_stretch` / `pitch_shift`; the phase vocoder lost on timbre and on polyphonic material — see `.growing/research/decisions/time-stretch.md` and `.growing/research/spikes/time_stretch.py` | — |
| dnn real models | **Resolved (SPRINT-04)**: asr runs whisper-tiny end-to-end with an exact-match log-mel frontend — see `.growing/research/decisions/dnn-real-models.md` | — |
| Char-level forced alignment | **Resolved — route A adjudicated no-production (SPRINT-16); route B landed (SPRINT-13)**: the whisper-tiny_timestamped bundle exposes `cross_attentions` in-graph (A3, zero torch), yet the prototype scored **201.8 ms** overall word-start MAE (110 ms continuous speech, 294 ms pause-dense — tiny-model attention smears into pauses) — the frozen 200–500 ms band means archive, not production. Annotator `--asr` prefill keeps snapping word boundaries to energy valleys (`oa::analysis::energyValleys`); a restart would try whisper-base/small on the same pipeline — see `.growing/research/spikes/forced-alignment.md` | annotation prefill quality |
| Annotation undo/redo | **Resolved (SPRINT-12)**: command-stack undo/redo in the annotation editor (`Ctrl+Z` / `Ctrl+Y`, 256-deep, value-match inverse) — see `docs/gui.md` | — |
| TTS G2P frontend route (D1) | **Decided (2026-12-19, SPIKE-277 maintainer-local)**: pre-phonemized bundle lexicon + in-tree G2P-lite is the main route; espeak-ng CLI demoted to opt-in external enhancement (data files are GPL-3.0 — never embed data or library); misaki/Open JTalk offline toolchain only | tts TASK-276/278 |
| whisper.cpp ggml second backend (D3) | **Investigated (SPIKE-279 maintainer-local)**: tensor-level backend vs ggml pipeline API is a structural mismatch; recommendation = stay single-ONNX, take quantization via ORT-native int4 weight-only behind a WER ≤0.3 % gate | reopen criteria in the spike doc |

## Non-goals (deliberate, not gaps)

- Exceptions as the primary error path (`Status`/`StatusOr` stays).
- `InputArray`/`OutputArray`-style polymorphic argument wrappers.
- GPU/OpenCL/CUDA execution layers (revisit only on real demand).
- GPL/LGPL dependencies, in any build configuration.

## Maintenance rules

- Releases follow the `docs/` conventions: bump version config,
  annotated tag, CHANGELOG fold-in.
- Performance-affecting PRs include before/after numbers from the benchmark
  harness against the same clip.
- This file is updated at each release: move done items to a short
  "landed" list, re-triage the rest.
