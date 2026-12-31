# ROADMAP

OpenAudio mirrors OpenCV's engineering model (modules + `BUILD_LIST` + core
types + highgui) for speech/audio. This file lays out where the project goes
next. Versions are **themes, not dates**; items move between versions as
reality dictates.

Status reference point: **v1.10.1 released** — the API freeze is cut, and
v1.0.1 through v1.10.0 have shipped on top of it; v1.10.1 is the
post-review structure-and-docs patch. v1.8.1 (2026-12-13) is a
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
**2026-12-23 release (v1.10.0)**: the whole-repo health check closes —
fuzzing infrastructure, MSan CI stabilization, fail-closed bundle
admission and the SPRINT-001~003 structural convergences ship in
v1.10.0; the technical-debt ledger below is closed out.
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
  lost on timbre ([`docs/decisions.md` § WSOLA](docs/decisions.md#time-stretch--pitch-shift--wsola-not-a-phase-vocoder); CHANGELOG 0.9.0 +
  1.0.1).
- **First AVX2 kernels** — runtime-dispatched FIR and the FFT magnitude
  loop, scalar fallback via `OA_DISABLE_SIMD=1` (CHANGELOG 1.0.1).
- **`imshow` X11 backend** — Xlib via `dlopen`, headless reports
  `NotImplemented` ([`docs/decisions.md` § imshow backend](docs/decisions.md#imshow-x11-backend--dlopen-in-tree-headless--notimplemented); CHANGELOG 1.0.1).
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
  [`docs/decisions.md` § dnn real models](docs/decisions.md#dnn-real-models--whisper-tiny-through-oadnn) for the decision summary. TTS deferred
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
  fallback remains deferred ([`docs/decisions.md` § dnn real models](docs/decisions.md#dnn-real-models--whisper-tiny-through-oadnn)).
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
  [`docs/decisions.md` § gui window backend](docs/decisions.md#oa-gui-window-backend--private-x11-run_x11).
- **`oa::annotation` — built-in speech annotation (landed, SPRINT-10).**
  Pure data model (tiers: span / speaker / transcription / point; per-tier
  label sets) + four interchange formats (JSON v2 source of truth, Praat
  TextGrid, NIST RTTM, NIST CTM, plus a v1 line-format compat read), an
  editable `oa::gui` annotation editor (drag-create/move/resize, keyboard
  flow, headless pixel-tested), and the `annotator` sample wiring WAV →
  VAD/ASR pre-label → correction → export. Ideas from Praat/ELAN/Label
  Studio/CVAT/stable-ts absorbed, zero code imported — see
  [`docs/decisions.md` § annotation formats](docs/decisions.md#annotation-formats--json-v2-source-of-truth--textgrid--rttm--ctm) and `docs/annotation.md`.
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
  ([`docs/decisions.md` § WSOLA](docs/decisions.md#time-stretch--pitch-shift--wsola-not-a-phase-vocoder)) — a second engine would have to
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

## 2026-12-23 全仓体检（诊断账本）

> 六维只读体检（架构 / 代码卫生 / 安全 / 环境文档），基线 HEAD `eb6de7a`（v1.9.0 之后，TASK-292）。
> 四路分派：architect / code-reviewer / security-engineer / engineering-steward，结论均带 file:line。
> **旧账清点**：2026-12-13 审查的 FB-1~9、S-1~13、A-1~8 经逐条实证**全部落地**（原子写、CI 纳入
> annotation+gui、JSON 深度限制、capi try 宏、istft 边界、annotator tick、highgui 错误处理器、
> int 回绕、ORT 版本钉住、SHA256SUMS 校验、日志钩子、会话内保存等），不再列为待办。
> 本节是诊断账本，非规划载体；实施一律经 `plan.md` + `gate-check` 四闸。

### 现状快照

- **结构健康**：15 模块依赖图零漂移（无循环、无反向），公开头零第三方泄漏，Non-goals 零侵蚀，
  `throw` 全仓 7 处（体检时点 opencv_bridge 三处尚未入 `docs/api-conventions.md` 豁免清单，
  SPRINT-008 TASK-348 已对账闭合），`TODO/FIXME` 0 处。
- **整洁健康**：`git status` 干净，333 tracked 文件，最大 1.7MB CC0 wav，build-*/.scratch/.growing 全 gitignored。
- **短板不在结构，在纵深防御与门面一致性**：默认构建的 MP3/OGG 解码面零 fuzz、asr MANIFEST fail-open、
  AGENTS.md 快速开始命令构建即失败、tts/generation 测试从未进 CI、packaging 停在 1.8.1。

### First Batch（S/M 改动 + 高收益 + 低风险，建议优先）

> ✅ **已全部落地**（SPRINT-001，TASK-301~308；见 CHANGELOG 1.10.0）——本表留档为历史记录，非待办。

| # | 事项 | 位置 | 严重度 | 改动量 | 收益 | 验证方式 |
|---|------|------|--------|--------|------|----------|
| FB-1 | **AGENTS.md 快速开始命令构建即失败**：`oa_test_dsp` 门条件只判 `BUILD_oa_dsp`，却链接 `oa_analysis oa_features` 且源文件 include `oa/analysis/analysis.hpp`；`BUILD_LIST=core,dsp,audiocodecs,features`（无 analysis）触发编译失败。对照 `golden` 门条件是 `BUILD_oa_dsp AND BUILD_oa_features AND BUILD_oa_analysis` | `tests/CMakeLists.txt:29-31`、`tests/unit/test_dsp.cpp:1`、`AGENTS.md:65`、`docs/architecture.md:71` | **High** | S | 文档承诺的命令能跑通；消构建列表变体盲区 | 门条件对齐 golden，本地按 AGENTS.md 命令构建通过 |
| FB-2 | **tts/generation 测试从未进 CI**：两模块带测试（`test_tts.cpp` 368 行/58 CHECK）但 9 个 CI job 的 BUILD_LIST 无一包含；本地能过（rc=0）即「能过但没人跑」——FB-2 旧盲区模式重演 | `.github/workflows/ci.yml`、`tests/CMakeLists.txt:104-109` | **High** | S | 两个已存在测试进回归网 | 任一 job BUILD_LIST 追加 `tts,generation`，推 CI 确认目标出现且通过 |
| FB-3 | **asr whisper 路径 MANIFEST fail-open**：MANIFEST 打不开时只 log 放行（注释自称 fail-closed 实为回落），与 `vad_neural.cpp:49`/`tts.cpp:353`/`sherpa_stream.cpp:359` 三处 fail-closed 自相矛盾；且降级日志默认无 sink 时是 no-op（静默） | `modules/asr/src/asr.cpp:886-894` | Medium | S | 消手册明令的 fail-open 回落，四处对齐 | 无 MANIFEST 拒绝或显式 `allow_legacy`（默认关）；负测试 |
| FB-4 | **默认构建 MP3/OGG 解码面零 fuzz**：dr_mp3 v0.7.5 + stb_vorbis v1.25 是默认构建里最大的两个第三方不可信解析面，fuzz 目标仅覆盖 wav/json/textgrid/ctm/rttm | `tests/fuzz/fuzz_targets.h:60-113`、`ci.yml:326`、`mp3_io.cpp:52`、`ogg_io.cpp:71` | **High** | S-M | 补默认构建最大解析面的 fuzz 覆盖 | 复用 harness 加 `feed_mp3`/`feed_ogg`，进 CI fuzz job + corpus 回放 |
| FB-5 | **bundle 声明文件路径未约束**：`model_path + "/" + manifest.get("model")` 直拼，MANIFEST 的 `model`/`voice_config`/`lexicon` 可含 `../` 或绝对路径，越界读宿主目录任意文件 | `tts.cpp:396`、`asr.cpp:974`、`sherpa_stream.cpp:396,412`、`vad_neural.cpp:64` | Medium | S | 堵 `../` 越界读取，一处 helper 收敛 4 调用点 | 拼接前校验纯文件名（拒 `/`、`..`、绝对路径）；负测试 |
| FB-6 | **tts 语音配置 JSON 解析器无深度限制**：`parseObject`↔`parseValue` 互递归无 depth（FB-3 同类，annotation 侧已有 kMaxDepth=256，这里漏）；voice_config 是用户 bundle 文件 | `modules/tts/src/tts.cpp:52-255` | Medium | S | 栈溢出 DoS 加固，与 annotation 侧对齐 | 加 depth>256 报错；可选加入 fuzz surface |
| FB-7 | **`Options.backend` 在 Recognizer 路径被静默忽略**：头文件承诺可注入注册 backend，但 `Recognizer::create` 六处硬编码 `createBackend("onnxruntime")`；StreamingRecognizer/tts 都尊重它——静默降级第三例 | `modules/asr/src/asr.cpp:910,920,967,1004,1015,1030` vs `asr.hpp:21-24` | Medium | S | 契约兑现，消第三处静默降级 | 六处改 `options.backend.empty() ? "onnxruntime" : options.backend` |
| FB-8 | **packaging/consumer 停在 1.8.1，v1.9.0 已发**：最新 tag v1.9.0 但三处 pin 未刷新，S-13 同款债复发 | `packaging/vcpkg/vcpkg.json:3`、`packaging/homebrew/openaudio.rb:12,15`、`examples/consumer/CMakeLists.txt:8` | Medium | S | 防 S-13 债滚第三次 | 重算 v1.9.0 tarball sha256，三处刷到 1.9.0 + CHANGELOG 补 housekeeping（**需拍板**是否随下个 tag） |

### 第二批（Medium/Low，可排期）

> ✅ **已全部落地**（SPRINT-002~005，TASK-309~324 与 336~338；见 CHANGELOG 1.10.0/1.10.1）——本表留档为历史记录，非待办。

| # | 事项 | 位置 | 严重度 | 改动量 | 备注 |
|---|------|------|--------|--------|------|
| S-1 | **asr.cpp 上帝文件**：匿名命名空间块 702 行（全文件 1079，较旧审查 +63%），whisper 前端/Slaney mel/贪心解码/转录构建混杂；moonshine/sherpa 已各自成文件，唯 whisper 留主文件。拆分临界点已越过 | `modules/asr/src/asr.cpp:26-727` | High | M | 照 sherpa.cpp 模式拆 whisper_frontend/decode；顺带收编三族重复的 proportioned-words/trim_ws/prepare_waveform 进私有 `transcript_util.hpp`。golden 兜底，纯结构移动零行为变化 |
| S-2 | **依赖图三处诚实性漂移**：`OA_DEPS_tts/generation` 声明 `dsp`/`dnn` 但零引用（v1.9.0 已按同标准删过 `OA_DEPS_asr` 的未用 features）；highgui 声明 `dsp` 无直接引用（经 features 传递） | `cmake/OpenAudioOptions.cmake:26,32-33`、`modules/tts/CMakeLists.txt:2`、`modules/generation/CMakeLists.txt:2` | Low | S | 删未用项或带日期注释记账；依赖图回零漂移 |
| S-3 | **README/文档门面落后一个版本**：`README.md:16` Status 写 v1.8.1（实际 v1.9.0）；`README.md:3,100` + `docs/architecture.md:16` + `tts.hpp:32` + `test_tts.cpp:1` 仍称 tts 为 stub（实际 piper-vits-1 已落地，`docs/modules.md:18` 是正确口径）；`ROADMAP.md:8` 基准行同落后 | `README.md:3,16,100`、`docs/architecture.md:16`、`modules/tts/include/oa/tts/tts.hpp:32` | Medium | S | 四处措辞对齐 modules.md；generation 保持 stub 描述 |
| S-4 | **C ABI 契约漂移**：`oa_read_wav` 文档写 "Read WAV"，实现已委托 `audiocodecs::read()` 按扩展名/magic 分发 MP3/OGG/FLAC/Opus | `modules/capi/include/oa/capi/oa_codecs.h:4,13` vs `oa_codecs.cpp:15` | Low | S | 头注释改 "Read audio (format-dispatched)" |
| S-5 | **sherpa unk 语义分叉**：`kUnkId` 死常量 + 注释称 "<unk> treated as blank" 但 offline `greedy_search` 从未引用，仅 streaming 实现（行为分叉，offline 可能把 unk 当普通 token 输出） | `modules/asr/src/sherpa.cpp:32,141-152` vs `sherpa_stream.cpp:329` | Medium | S | **需拍板**：核对 upstream offline transducer 语义后补分支或删常量修注释 |
| S-6 | **opus 自研 demux 无 fuzz + pending 无上限**：`WITH_OPUS` 可选构建，边界检查逐条看对但 `pending` 累积无上限可撑内存 OOM | `opus_io.cpp:137-202`（:185） | Medium | S | 随 FB-4 加 `feed_opus` target；pending 加上限（如 1MB） |
| S-7 | **onekey_start.sh 样例名单硬编码 9 个，实际 20 个**：`samples`/`ls` 永远列不出 buffer_ops/filters_demo/wav_formats/transcribe_wav/player/annotator 等 14 个 | `onekey_start.sh:325-326` | Medium | S | 名单补全或改动态枚举 `build/samples/**` 可执行文件 |
| S-8 | **moonshine 靠错误文案匹配 fallback**：`find("input count mismatch")` 匹配 ort_backend 错误文案，措辞一改就静默断；`Session::inputInfo()` 已存在可按输入数判定 | `modules/asr/src/moonshine.cpp:279-281` vs `ort_backend.cpp:78` | Low | S | 改用 inputInfo 计数选择 run 形态 |
| S-9 | **StreamingFbank 全量保留样本**：`buffer_` 不释放已消费前缀，16kHz ≈64KB/s，1 小时会话 ~230MB 线性增长 | `modules/asr/src/kaldi_fbank.h:289` | Low | M | drain 后丢弃已消费前缀，或文档声明内存边界 |
| S-10 | **corpus SHA256SUMS 无人校验**：文档承诺 corpus 由 SHA256SUMS 钉住，`fuzz_replay.cpp:49` 只跳过不校验（testdata 侧已接 ctest） | `tests/CMakeLists.txt:151-158` vs `docs/testing.md:44` | Low | S | corpus 校验并入现有 sha256sum -c 测试目标 |
| S-11 | **ort_backend 版本打印绕过日志策略**：FB-9 修复用 `fprintf(stderr)`，绕过本库 log 策略（装 sink 的宿主看不到） | `modules/dnn/src/ort_backend.cpp:43-44` | Low | S | 改走 `log_line(LogLevel::Info, …)` |
| S-12 | **reset() 吞失败**：`sherpa_stream.cpp:504` `(void)impl_->initFromGraph()` 重置失败后 recognizer 处于坏状态却照常工作 | `modules/asr/src/sherpa_stream.cpp:504` | Low | S | reset 改返回 Status 或失败置错误标志 |
| S-13 | **tts parseNumber/\\u 转义无校验**：strtod 吞畸形数字（"1.2.3"/"e5" 静默取前缀）；`\\u` 4 位 hex 未校验 | `modules/tts/src/tts.cpp:237-251,190` | Low | S | 尾字符 + hex 校验，畸形报 InvalidArg |
| S-14 | **whisper 路径重复 resample**：`run()` 对同一音频做两次 resample/clone（preprocessAudio + VAD 块）——纯性能浪费 | `modules/asr/src/asr.cpp:824-850` | Low | S | 复用第一次的 mono_16k |
| S-15 | **check_msan_job.py 孤儿脚本**：自述校验 ci.yml MSan job，但既没接 CI 也没写进文档 | `scripts/check_msan_job.py` | Low | S | 接进 CI 一个 step 或在 building.md 登记 |
| S-16 | **.gitignore 缺 .trae/ .agents/ 条目**：`.trae/sop/learn.md` 等 SOP 文件、`.agents/` 顶层新文件会变 untracked 噪声（plan.md 被 `plan.md` 规则兜住，其余没有） | `.gitignore` | Low | S | 加 `.trae/`、`.agents/`（**需拍板**是否 track 部分） |
| S-17 | **onekey default profile ≠ CMake 默认集**：onekey 的 default/speech profile 无 `annotation,gui`，与 `OpenAudioOptions.cmake:37` 宣称的默认集不一致 | `onekey_start.sh:22,25` vs `cmake/OpenAudioOptions.cmake:37` | Low | S | 对齐或 usage 注明差异（**需拍板**） |

### 技术债记账（可欠，触发条件明确）

SPRINT-003（2026-12-23）已清账：六项债全部收敛或处理（TASK-325~330），触发表留档如下。

| 债 | 现状 | 可欠原因 | 必须收敛的触发条件 |
|----|------|----------|-------------------|
| X11 双加载器同构重复 ~40 行 | **已收敛（SPRINT-003 TASK-329）**：共享 `internal/oa_internal/x11_dlopen.hpp`（模板加载器 + 成员指针符号绑定） | — | 第三个 X11 消费者直接复用共享头 |
| generation dnn 依赖声明未用 | **已处理（SPRINT-002 TASK-314）** | — | — |
| 原子写 helper 两份 | **已收敛（SPRINT-003 TASK-327）**：共享 `internal/oa_internal/atomic_write.hpp`（text/bytes 双入口）；gui 本地副本亦已收编（SPRINT-006 TASK-334），opus 写路径为最后一份、SPRINT-007 TASK-343 收敛——全仓唯一实现 | — | 新写路径一律走共享头（AGENTS.md internal/ 准入） |
| `Session::outputInfo` 零 in-tree 消费者 | **已记账（SPRINT-003 TASK-326）**：`dnn.hpp` 已加「暂无消费者」注释 | — | 出现真实消费者时更新注释 |
| json.cpp 799 行 | **已拆（SPRINT-003 TASK-328）**：主文件 190 行 + 私有 `json_parser` / `json_schema` 两个 TU | — | — |
| gui 窗口后端无接口（自由函数 run_x11） | **已抽象（SPRINT-003 TASK-330）**：私有 `WindowBackend` 接口，`run_x11` 变分派入口；公开面零扩 | — | Wayland/Win32 第二后端出现时实现该接口（先写 ADR） |

### 新增记账（SPRINT-010，2026-12-28）

| 债 | 现状 | 可欠原因 | 必须收敛的触发条件 |
|----|------|----------|-------------------|
| test_audiocodecs `bad_opus` 用例嗅探错路由：`OpusHead` 在偏移 205 > 嗅探窗 100（`format.cpp:157-166`），用例实际钉住 OGG 表面而非 opus_io | **已收敛（2026-12-30）**：按账本预案第二式重标——用例如实改名 `misrouted_opus`，注释说明 OpusHead 在 100 字节嗅探窗外 → 实际路由到 stb_vorbis，并新增 `ogg:` 消息断言把嗅探窗边界钉成契约；真正的 opus 表面拒绝契约仍由 TASK-355 用例（OpusHead 入窗 + `opus:` 断言）覆盖。WITH_OPUS 树验证：`ogg:` 断言真实命中（非空过） | — | 已销账 |

### 新增记账（SPRINT-011，2026-12-28）

| 债 | 现状 | 可欠原因 | 必须收敛的触发条件 |
|----|------|----------|-------------------|
| OGG setup 硬帽的 64MB 依据基于当前 vendored stb_vorbis 的结构性界（CODEBOOK_LIMIT=2^18、ch≤16、part_size≤max_vector→temp≤8.4MB） | **已记账（SPRINT-011 TASK-357）**：`ogg_io.cpp` `kStbAllocBufferBytes`，依据+探针实证在 plan 归档 | 界由 stb 源码保证，当前版本成立；合法 fixture 实测仅需 0.2MB | stb_vorbis.c 版本升级时重审帽值与界假设 |
| OGG 成功路径 pcm→AudioBuffer 拷贝瞬时双峰值（合法 ~51 分钟立体声 = 2×1GiB） | **已收敛（SPRINT-013 TASK-362）**：FLAC/OGG/Opus 三累积面改 `AudioBuffer::adopt` O(1) 窃取堆缓冲，5 分钟 Opus 实测峰值 RSS 241,388→139,400 KB（降 42.2%）；行为零变化（钉住测试原样绿） | — | 已销账 |
| 近帽敌意流 → 解码 temp NULL 崩溃路径：敌意流可把 setup 消耗推到接近 64MB 帽后「恰好成功」，此时解码 temp（≤8.4MB）走 `temp_block_array`→`make_block_array`（stb_vorbis.c:944、947-955、2145-2147）无 NULL 检查 → 崩溃而非干净拒绝 | **已收敛（2026-12-30，probe 守卫）**：不 patch stb（禁区）、不做并行头解析器（分歧风险）——改用「探测打开」：四个 stb open 点（ogg_io 内存/文件 + stream 内存/文件）先用缩减预算 `kStbSetupProbeBytes = 帽 − 8MiB 结构性解码 temp 界 − 1MiB 余量 = 55MiB` 在同一缓冲区上探测；探测成功 ⟹ setup 消耗有界 ⟹ 解码 temp 结构上不可能与 setup 区碰撞 ⟹ `make_block_array` 未检查 NULL 路径不可达。探测 outofmem → 近帽敌意流干净拒绝（消息仍点名 67108864，钉扎契约不变）；探测其他错误 → 落回真实 open 的规范消息（非法流行为零变化）。实证：`gen_nearcap_ogg.py` 位级手术生成 18 本 dummy codebook（58.7MiB setup，插桩 stb 实证 `setup_memory_required=61533152`）——无守卫 DECODE OK（进入危险区），有守卫近帽拒绝；fixture 钉进 `corpus/ogg/regression_nearcap_setup.ogg` + oom_repro 第三例 | — | 已销账。重审触发器不变：stb_vorbis.c 版本升级时重验 8MiB 解码 temp 界与探测预算 |

### 新增记账（SPRINT-013，2026-12-30）

| 债 | 现状 | 可欠原因 | 必须收敛的触发条件 |
|----|------|----------|-------------------|
| **FLAC `decode_flac_bytes` 类型混淆（High，批次外既有缺陷，SPRINT-013 审查发现）**：内存路径把 `FlacMemSource*`（`&source`）作为唯一 client_data 传入 `FLAC__stream_decoder_init_stream`（`flac_io.cpp:150-152`），但 `flac_write`/`flac_metadata`/`flac_error` 都强转 `FlacContext*`（`:36,64,71`）——libFLAC 单一 client 槽服务两个不兼容结构体。metadata 回调写 offset 0/4 砸坏 `source.data` 指针、write 回调把 `source.pos` 当 vector push_back（offset 16 越界写栈）= UB/潜在崩溃。合法 FLAC `decodeMemory` 零测试覆盖（test_audiocodecs 仅 malformed，靠错误路径侥幸绿）故漏检；fuzz 目标无 .flac。文件路径（`read_flac_file`，init_file，client=&ctx）正确且被测试 | **已收敛（hotfix，2026-12-30，用户拍板「那你修复」）**：合并 FlacMemSource 进 FlacContext（libFLAC 单一 client 槽 → 单一类型），flac_read 改读 `ctx->data/size/pos`，decode_flac_bytes 传 `&ctx`；补合法 FLAC `decodeMemory == read()` 逐位回归测试（OA_HAVE_FLAC 块）。前后实证：修复前新测试 SIGSEGV（exit 139），修复后过；三树全绿（FLAC 24/24 / 默认 26/26 / Opus 24/24） | — | 已销账（含防御纵深，2026-12-30）：.flac 已加入 fuzz 面（`feed_flac` + `fuzz_flac` 引擎目标 + `corpus/flac/` 种子 ×3，replay 驱动全工具链覆盖）——漏检的另一半根因（fuzz 无 FLAC 覆盖）已闭合 |
| **OGG 整缓冲立体声越界读（Medium，批次外既有缺陷，SPRINT-013 审查发现）**：`drain_stb_vorbis` 的 `pcm.insert(pcm.end(), outputs[0], outputs[0]+add)`（`ogg_io.cpp:61`）从单声道缓冲 `outputs[0]` 连续读 `n×channels` 个 float——stb 的 outputs 是 per-channel 独立缓冲（stb_vorbis.c:4629/5189，尺寸 blocksize_1）。立体声下越界读 + 每帧 planar 拼接而非 interleaved（违反 AudioBuffer interleaved 契约，types.hpp:25）。自 TASK-251 起仅 mono fixture 被测试，故未暴露 | **已收敛（2026-12-30）**：`drain_stb_vorbis` 改 per-channel 交织读（镜像 `interleave_vorbis`；mono 序列逐位不变）。立体声 fixture `tone_stereo_44100.ogg`（ffmpeg 440/660 Hz 双正弦 join，CC0）落地，前后实证：修复前 M2 恒等测试 10 处 FAIL，修复后全绿。SPRINT-013 审查 M2 立体声 OGG 恒等测试解锁（`test_codec_stream`，file+memory 双工厂 ×5 块大小）；`test_audiocodecs` 补立体声布局断言（L/R 差分频率可辨）；fuzz corpus 补 `ogg/seed_stereo.ogg`——「fuzz corpus 无立体声 OGG」缺口同步闭合 | — | 已销账 |

### 待用户拍板

1. **First Batch 范围**：以上 FB-1~8 是否照单全收？FB-4（MP3/OGG fuzz）改动量 S-M 最大，可单独排。
2. **S-5 sherpa unk 语义**：需先核对 upstream offline transducer 对 unk 的真实语义，再定补代码还是修注释。
3. **FB-8 packaging 刷新时机**：v1.9.0 三处 pin 现在补，还是随下个 tag 一起走？（S-13 已滚过一次）
4. **S-16 .gitignore**：`.trae/`、`.agents/` 是否入库？影响 SOP 是否初始化。
5. **S-17 onekey profile**：default profile 是否对齐 CMake 默认集（加 annotation,gui）？

> 以上 5 条已全部裁决并落地（SPRINT-001~003）：FB 照单全收、unk 走 SPIKE-309 实证后修码、pin 已刷 v1.9.0、`.agents/` 入库忽略、profile 已对齐。本节留档。

---

## 2026-12-23 架构评估账本（v1.10.0 发布后）

> 依据：发布后架构评估（依赖表/公开头泄漏/core 方向/拓扑验环/ADR 引用核查，全部带实证）。
> 结构面总判：**优等生**——15 模块 DAG 零环、`OA_DEPS_*` 与实含一致、公开头零第三方泄漏、
> core 零上层依赖、债账机制连续三个 sprint 运转。真正的短板是「设计理由的持久化」（A-1）。
> 本节是诊断账本非规划载体；实施一律经 plan.md + 四闸。

| # | 事项 | 位置 | 严重度 | 改动量 | 建议 / 触发条件 |
|---|------|------|--------|--------|----------------|
| A-1 | **ADR 引用悬空**：ROADMAP/AGENTS 引用 `.growing/research/decisions/*.md` 十余处（WSOLA 选型、imshow 后端、gui-x11、multichannel-stft、time-stretch、dnn-real-models 等），但该目录在本工作副本不存在——设计理由不可恢复，只剩 CHANGELOG 部分补偿。这是 local-only ADR 政策的固有张力：零仓库噪声 ↔ 单点故障 | `ROADMAP.md`（10+ 处引用）、`AGENTS.md` | **Medium** | S | 关键决策以一段摘要回写 `docs/`（不重建 research 树，守硬规则 6）；CHANGELOG 已覆盖部分决策的可接受现状则明确记账销项。**已销账（SPRINT-004 TASK-332/337/338）**：`docs/decisions.md` 已建（8 条决策摘要），全部悬空引用改指 |
| A-2 | **`internal/` 共享树无准入标准**：仅 2 个头（atomic_write、x11_dlopen，均为 SPRINT-003 收敛产物），没有「什么能进」的判据；再有几个「顺手的公共 helper」就长成 util 垃圾桶（反模式第 4 条） | `internal/oa_internal/`、`AGENTS.md` | Medium | S | AGENTS.md 加一行准入判据：跨模块 + 同构 ≥2 份 + 不引公开依赖，三者缺一不可。**已落地（SPRINT-004 TASK-333）**：判据已入 AGENTS.md「internal/ shared tree」条 |
| A-3 | **packaging 三处 pin 停在 v1.9.0**：v1.10.0 tarball 已随 tag 生成，`vcpkg.json`/`portfile.cmake`/`openaudio.rb`/`examples/consumer` 未刷——S-13 同款债第四次滚动窗口已打开 | `packaging/vcpkg/*`、`packaging/homebrew/openaudio.rb:12,15`、`examples/consumer/CMakeLists.txt:8` | **High**（流程债） | S | 下载 v1.10.0 tarball 算 sha256/sha512 后四处刷至 1.10.0；CHANGELOG 1.10.0 已预告此动作。**已销账（TASK-331 刷至 v1.10.0；v1.10.1 发布后随发版刷新至 v1.10.1，lockstep 窗口当轮关闭）** |
| A-4 | **CI 真实运行留证缺失**：v1.10.0 推送后 Actions 首次带 `tts,generation`（FB-2）、`gui,highgui`（SPRINT-003 VERIFY 扩容）、fuzz 引擎 target、`check_msan_job.py` step 实跑，本地无法验证 CI 侧行为 | `.github/workflows/ci.yml` 各 job | Medium | S | **已留证（SPRINT-004 TASK-335，run 51238133879）**：8/10 job 绿（含 MSan/ASan/TSan/fuzz/ORT/default+tts+generation）；Windows 红=fuzz corpus SHA256 CRLF（`.gitattributes` 漏钉 `tests/fuzz/corpus/** -text`，一行修，转 FOLLOWUP-CI-1）；macOS 红=arm64 runner 容量（转 FOLLOWUP-CI-2；**2026-12-28 复发且慢性化**：run 52290476647 + 全量重跑连续两次 "not acquired by Runner"（均 15m1s、零步骤执行）——arm64 容量池紧张。代码无关证明：345b581 与上一个 macOS 绿 run（c00998e，42s）唯一差异 = tests/CMakeLists.txt +32 行，macOS job 未传 BUILD_SHARED_LIBS 故该块不激活。处置：不再第三次重试；后续任意实质 push 自然重试；候选 = macos-latest 换 macos-13（Intel）runner 绕开 arm64 容量池（CI 策略变更，用户拍板）。**2026-12-31 落地（用户拍板选 Intel 方案）**：run 52728075521 重跑仍 "not acquired by Runner"（零步骤）坐实慢性化 → `ci.yml` macOS job `runs-on: macos-latest` → `macos-13`（Intel x86_64 池，不受 arm64 容量影响；纯 build+ctest 腿，arch 无语义影响），注释内含回退条件。FOLLOWUP-CI-2 重审触发器不变：arm64 容量回稳后可切回 macos-latest |
| A-5 | **gui 模块双重身份**：通用 widget 库 + annotation 编辑器共模块。**2026-12-23 架构评审改判**：原「两类改动节奏差一个数量级」前提被 git 历史推翻——变化热点是 X11 后端（`x11_backend.cpp` 12 commits）而非编辑器（annotation_editor hpp+cpp 共 5 commits）；且编辑器只消费既有 widget 原语，未超出 widget 库。评审结论：**暂不拆模块，修反向耦合**（SPRINT-006 TASK-339/340 已落地：keys:: 归位 message.hpp、help_overlay 断言反转） | `modules/gui/`、`OA_DEPS_gui` | Low | L | 升级拆模块（gui + gui_annotation，含公开头破坏性变更）的四条可判定判据，任一命中即动：① 编辑器需要自己的非 core/非 widget 依赖；② 出现第二套窗口/事件模型或独立线程模型；③ 出现第 3 个「编辑器私有且外部不用」的域文件；④ 出现只想链 widget 不想链 annotation 的真实外部消费者 |
| A-6 | **`gui/annotation_layer.cpp` 第 4 份原子写本地副本**：技术债表已记为可选跟进；共享头现已对所有模块可见，接入是纯收益 | `modules/gui/src/annotation_layer.cpp:90` | Low | S | 接入 `internal/oa_internal/atomic_write.hpp`（消息文案保持 `save_annotations:` 前缀原语义）。**已收编（SPRINT-006 TASK-334）** |
| A-7 | **`textgrid.cpp` 704 行为新的最大源文件**：json.cpp 799 行时在 SPRINT-003 已拆，textgrid 尚未越过临界点 | `modules/annotation/src/formats/textgrid.cpp` | Low | M | **已拆（SPRINT-005 TASK-336）**：主文件 143 行 + 私有 `textgrid_parser.hpp/.cpp`（json 拆分同款模式，reviewer byte-diff 放行） |
| A-8 | **generation 空壳模块**：仅 core 依赖、无实现；占位模块易被当杂物间（已在依赖表注释记账） | `cmake/OpenAudioOptions.cmake:33` | Low | — | 保持现状；实装时按账本二选一（删或补实现） |
| A-9 | **opus_io 第 5 份原子写实现（2026-12-23 销账审计新发现）**：`write_opus_file` 尾部内联 tmp+rename，与 wav_io 原实现同构（错误文案同款）；TASK-327 收敛时漏网——藏在 `WITH_OPUS` 可选构建后，默认构建不编译，两轮排查（技术债表 + 架构评审）均未覆盖 | `modules/audiocodecs/src/opus_io.cpp:446-465` | Medium | S | **已收敛（SPRINT-007 TASK-343）**：改调共享 `internal/oa_internal/atomic_write.hpp`，WITH_OPUS=ON 真实编译验证（libopus-dev 本地解包）零新增警告；全仓原子写终归唯一实现（grep 实证） |
| A-10 | **gui 三个零调用公开 setter**：`set_waveform_color` / `set_cursor_color`（`waveform_view.hpp`）、`set_timeline`（`annotation_layer.hpp`）仓内零引用——公开 API 面（v1.x 冻结），用户拍板保留 | `modules/gui/include/oa/gui/waveform_view.hpp:41,43`、`annotation_layer.hpp:46` | Low | S | 保留+头注释标注「No in-tree consumer」（SPRINT-008 TASK-350 落地）；触发条件：真实消费者出现时补文档示例，或下下个 minor 议删（breaking，需 CHANGELOG Removed） |
| A-11 | **GCC 15.2 libstdc++ `-Wfree-nonheap-object` 既有诊断**：conda GCC 15.2.0 的 `bits/new_allocator.h:172` 对 `std::vector<unsigned char>` 析构报误报类警告（`tests/unit/test_fuzz_parsers.cpp:228` 内联触发）；v1.10.3 发版验证实证非新增——该文件与 `CMakeLists.txt` 在 v1.10.2..HEAD 区间 git diff 为空（同源码 + 同工具链 + 同旗标 ⇒ 同诊断），不触「零新增警告」闸 | `tests/unit/test_fuzz_parsers.cpp:228`（触发源；诊断位置在工具链头，非仓内文件） | Low | S | **已收敛（2026-12-30）**：conda GCC 15.2.0 复现确认后，`test_fuzz_parsers.cpp` 的 `feed_flips` 加局部 `#pragma GCC diagnostic ignored "-Wfree-nonheap-object"`（仅 GCC ≥ 15 且非 clang 时生效，其余工具链警告保持开启）；先试过重构造内联路径（迭代器范围构造）——无效，析构路径同样触发，属 GCC 内联后丢失分配出处的固有模式。GCC 15.2 树全量重建零警告、ctest 12/12。已销账 |

**建议 SPRINT-004（最基础批）**：A-3 + A-1 + A-2 + A-6——全是 S 改动量、零业务行为变化的地基项：
把发布闭环补完整（pin）、把设计理由钉进仓库（ADR 摘要）、把共享树的规矩写死（准入判据）、把最后一份原子写副本收编。A-4 依赖 CI 跑完，随批检查。A-5/A-7/A-8 纯记账不排期。

---

## 2026-12-23 外部吸收面调研账本（v1.x exploration round 候选）

> 五领域调研（audio IO / 特征 / 应用 / 标注工具 / 学习），tech-spiker 带许可实查
> （来源 URL 存调研记录）。所有「吸收」项均为候选，立项时照例走 plan + 四闸；
> 「拒绝」项已查实许可，**防下次重查**。与本节并行的既有约束：硬规则 1/2（in-tree
> first、默认栈 PD/MIT/MIT-0）、bundle 准入 allowlist 含 CC-BY-4.0（带署名，
> `bundle.hpp:37-41`）、Non-goals（训练侧不碰）。
> 两处事实修正入档：stable-ts 为 **MIT**（非 GPL）；bundle 准入已含 CC-BY-4.0。

### 领域优先项（下一 round 从这里挑）

| 领域 | 最优先吸收项 | 具体吸收物 | 代价 |
|------|------------|-----------|------|
| audio IO | AIFF 读取器 in-tree 自研 — **已落地（SPRINT-009 TASK-352）**：`aiff_io.cpp`（FORM/AIFF/AIFC chunk 遍历、COMM 80-bit IEEE extended 手工解码、SSND 大端 PCM 8/16/24/32-bit）+ magic 分发接入；AIFF-C 仅 NONE/twos/sowt，其余报 NotImplemented 带具体码；fixture 由 `gen_aiff_fixtures.py` 自研合成（PD），入 SHA256SUMS。写路径/流式 read 挂账（触发条件=真实需求） | 照 `wav_io.cpp` 模式加 `aiff_io.cpp`（FORM/COMM/SSND chunk、80-bit IEEE extended、大端 PCM）+ magic 分发；自研 = PD | S |
| 特征 | mel 互操作声明 + kaldi 对齐 golden — **已落地（SPRINT-009 TASK-351）**：`mel.hpp`/`mfcc.hpp`/`docs/modules.md` 明示 HTK scale 与 librosa/torchaudio/kaldi 差异表；golden 落在 `tests/unit/test_asr.cpp`（features filterbank 与 kaldi filterbank 各自对冻结 HTK 参考逐 bin 比对 + 同一 kaldi 权重经两侧「加权 + 自然对数」逐值比对），容差紧到任一侧换 Slaney 必 fail；定稿未借外部参考向量 fixture（in-tree 冻结参考即可，零行为变化） | `mel.hpp`/`mfcc.hpp` 公开头与 docs 明示 HTK scale 及与 librosa（Slaney+norm）/torchaudio 的已知差异表；`fbankFromSpectrogram` vs kaldi-native-fbank 逐值对照测试 + 参考向量 fixture（只借测试向量，不引代码） | S |
| 相关应用 | 麦克风实时流式 ASR demo | `samples/asr/live_transcribe`：组合既有 `AudioCapture` + `NeuralVad` + `StreamingRecognizer`（sherpa-onnx 官方 demo 交互形态，零新算法）——「能力已齐、展示未齐」的最大空档 | M |
| 标注工具 | Praat TextGrid 互操作语料 + 嵌套 tier 行为声明 | Praat 产的真实 fixture（嵌套 interval tier、空 tier、Point tier、非常规刻度）入 corpus，钉住解析容错；嵌套层先声明「读时拍平/拒读」明确行为（现数据模型是扁平 Tier，`types.hpp:66-72`）；顺带 MFA（MIT）/stable-ts（MIT）/whisperX（BSD-2）导出兼容性 golden——本仓 CTM/TextGrid 导出能被三工具原样读回 | S-M |
| 学习 | CAM++ 说话人嵌入 bundle（3D-Speaker，Apache-2.0） | ONNX 导出 → 新 bundle 族 + `analysis` 嵌入 API；解锁 diarization + RTTM speaker 自动预标两条线。顺路快赢：DNS-MOS（CC BY 4.0，恰在准入名单内）→ `analysis::dnsMos` 类 API，与 `estimateSnr` 互补 | M |

顺带小项（各 S，可随上表任务同批）：CC0 真实语音 fixture（VoxPopuli 取 1-2 条入
`samples/testdata/speech/` + SHA256SUMS）；合成多声道 fixture（确定性生成脚本造
3/6 声道去相关信号——现实 CC0 多声道语料几乎不存在，真实件挂账等需求）。

### 挂账清单（有候选价值，触发条件明确，暂不排期）

| 项 | 触发条件 |
|----|---------|
| CQT / chroma（公式吸收，不 vendor librosa ISC 代码） | 音乐域需求出现 |
| LFCC / PLP（从既有 fbank+DCT 派生） | 出现下游消费者 |
| ESPnet/wenet global-CMVN 推理侧 `applyGlobalCmvn(stats)` | 真实模型 bundle 带 CMVN stats |
| ELAN EAF 只读导入（按 MPI 公开 spec 自研；ELAN 软件本体非 OSI，只吸收格式） | 嵌套/多 tier 需求落地后 |
| RB/audino（MIDAS，MIT）键盘流交互打磨 | editor 交互专项 |
| Kaldi segments/utt2spk 惯例 | 随 diarization 立项 |
| MP3/OGG 增量解码 API、录音+即时转写 pipeline、VAD 分段录音工具 | 各出现真实消费者 |
| Common Voice / VoxPopuli 带 transcript 语料量产 | testdata 现有样本不够时 |
| wespeaker（代码 Apache 但权重混合 VoxCeleb 争议许可） | CAM++ 路线不通时再评估 |
| 自训 KWS 权重（openWakeWord 官方权重 NC 永拒，自训路线另议） | 关键词唤醒需求出现 |

### 拒绝清单（已查实，防重查）

| 项 | 一句理由 |
|----|---------|
| FDK-AAC / faad2 | AGPL-3.0 / LGPL-2.1，硬规则 2 双杀；无 PD/MIT 路线的 AAC 解码 |
| Matroska/WebM（含 libwebm） | 视频容器+编解码面，超出音频库范围 |
| IRCAM / ambisonics、STRAIGHT、SPTK | 无需求场景 / 非自由许可 / in-tree pitchF0 已覆盖 |
| ELAN 软件本体 | 非 OSI 开源（EULA 受限）；只可吸收公开 EAF spec |
| openWakeWord 官方权重 | CC BY-NC-SA，NC 永不入 bundle |
| pyannote HF community 权重 | gated/consent 制、许可不明；diarization 走 CAM++ 替代 |
| Label Studio / CVAT 导出互导 | 工具私有 schema，映射成本 > 收益，JSON v2 已覆盖 |
| SentencePiece 直接依赖 | in-tree tokenizer 已覆盖现有全族；出现 spm 格式 bundle 再议 |
| 训练侧集成（ESPnet/wenet/pytorch） | 库定位推理 + bundle 入口，训练是上游的事（Non-goals 精神） |

---

## Spikes (research before committing to a design)

| Question | Status / Options | Blocks |
|----------|------------------|--------|
| PNG encoder | **Resolved**: in-tree deflate encoder with two whole-image filter strategies (`highgui/deflate.cpp`, [`docs/decisions.md` § PNG deflate](docs/decisions.md#png-in-tree-deflate--two-whole-image-filter-strategies--palette)); palette PNGs shipped in v1.0.1 | — |
| Thread pool vs fork-join | **Resolved**: persistent pool shipped; default serial, nested parallel degenerates gracefully | — |
| GUI backend for `imshow` | **Resolved**: X11 via `dlopen` (in-tree, no link dependency); headless reports `NotImplemented` — see [`docs/decisions.md` § imshow backend](docs/decisions.md#imshow-x11-backend--dlopen-in-tree-headless--notimplemented) | — |
| GUI window backend for `oa::gui` | **Resolved (SPRINT-11)**: private X11 backend in `modules/gui` (`run_x11` event loop, keysym→ASCII, `on_tick` timer hook, headless → `NotImplemented`); no code shared with highgui (different event models) — see [`docs/decisions.md` § gui window backend](docs/decisions.md#oa-gui-window-backend--private-x11-run_x11) | — |
| Multi-channel STFT | **Resolved**: per-channel `stft_channels` / `stft_complex_channels` / `istft_channels` (vector of spectra; mono path untouched) — see [`docs/decisions.md` § multichannel STFT](docs/decisions.md#multichannel-stft--per-channel-api-mono-path-untouched) | — |
| Time-stretch / pitch-shift | **Resolved**: WSOLA shipped as `time_stretch` / `pitch_shift`; the phase vocoder lost on timbre and on polyphonic material — see [`docs/decisions.md` § WSOLA](docs/decisions.md#time-stretch--pitch-shift--wsola-not-a-phase-vocoder) (prototype data was maintainer-local, not committed) | — |
| dnn real models | **Resolved (SPRINT-04)**: asr runs whisper-tiny end-to-end with an exact-match log-mel frontend — see [`docs/decisions.md` § dnn real models](docs/decisions.md#dnn-real-models--whisper-tiny-through-oadnn) | — |
| Char-level forced alignment | **Resolved — route A adjudicated no-production (SPRINT-16); route B landed (SPRINT-13)**: the whisper-tiny_timestamped bundle exposes `cross_attentions` in-graph (A3, zero torch), yet the prototype scored **201.8 ms** overall word-start MAE (110 ms continuous speech, 294 ms pause-dense — tiny-model attention smears into pauses) — the frozen 200–500 ms band means archive, not production. Annotator `--asr` prefill keeps snapping word boundaries to energy valleys (`oa::analysis::energyValleys`); a restart would try whisper-base/small on the same pipeline — see [`docs/decisions.md` § forced alignment](docs/decisions.md#char-level-forced-alignment--route-a-no-production-route-b-only-in-tree) | annotation prefill quality |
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
