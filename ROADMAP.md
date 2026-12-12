# ROADMAP

OpenAudio mirrors OpenCV's engineering model (modules + `BUILD_LIST` + core
types + highgui) for speech/audio. This file lays out where the project goes
next. Versions are **themes, not dates**; items move between versions as
reality dictates.

Status reference point: **v0.7.0 released**; the performance and streaming
work described in v0.8 below is already merged in tree (12 commits on top of
the release) and becomes the next release.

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

## v0.8 — Performance & streaming (landed in tree, to be released)

The post-v0.7 optimization wave; releasing it documents the new baseline.

- **dsp**: radix-2 real FFT (`RealFft`), `real_autocorrelation`,
  `StftStream` (incremental STFT, batch-identical), anti-aliased polyphase
  sinc resampler, `mix_to_mono_into`, row-direct STFT output,
  `stft_complex` / `istft` (overlap-add inverse via `ComplexSpectrogram`),
  filter family (RBJ biquads, `apply_fir`, `fft_convolve`).
- **features**: sparse mel filterbank, reusable `MelFilterbank`,
  `MelOptions` window/center passthrough, tabulated MFCC DCT, spectral
  descriptors (centroid/bandwidth/rolloff/flatness/flux) + `delta`.
- **analysis**: pitchF0 on FFT-ACF; parallel VAD frames.
- **core**: `oa::parallel_for` / `oa::setNumThreads` (default serial);
  buffer ops — `add` / `mix_weighted` / `concat` / `reverse` / `pad` /
  `clip` / `normalize_peak` / `normalize_rms` / `quantize` and the channel
  family (`split_channels` / `merge_channels` / `convert_channels` /
  `swap_stereo`).
- **audiocodecs**: 24-bit PCM + `WAVE_FORMAT_EXTENSIBLE` read, streaming
  `read()`, 24-bit write.
- **build/CI**: Release default, `-Wall -Wextra`, `install()` +
  `find_package(OpenAudio)`, ASan+UBSan CI job.
- **bindings**: zero-copy `Audio.data()` / `Mel(copy=False)` views.
- Reference numbers (38.5 s 16 kHz mono clip, Release): `stft` 7.5 ms,
  `melSpectrogram` 8.4 ms, `pitchF0` 31 ms serial / 11 ms @4 threads,
  `resample` 7.2 ms — roughly **4600× realtime** per stage, serial.

---

## v0.9 — Runtime & ergonomics (next work)

Theme: close the gaps that make the library *comfortable* to build products
on, mirroring the OpenCV pieces we deliberately skipped so far.

1. **Zero-copy ROI for `AudioBuffer`** (core). Shared-storage views with
   explicit lifetime, mirroring Mat ROI (today `view()` deep-copies).
   *Why*: segmentation, streaming slices and bridging all want views.
2. **Persistent thread pool** behind `oa::parallel_for` (core). Spawn
   workers once per process, reuse across calls; keep serial default and
   bit-exactness guarantees.
3. **ASR frontend helpers** (features). Linear fbank, dB/log conversions,
  CMVN/mean-norm utilities — everything an ASR frontend needs besides mel.
4. **Performance harness** (tests). `oa_bench_*` executables as regular
   targets with numbers recorded per run; a perf-regression guard in CI,
   mirroring OpenCV's perf tests. (Today the benchmark is a throwaway
   script.)
5. **PNG for `imwrite`** (highgui). Currently PPM-only; vendor a
   permissive encoder (see Spikes). Also colorize against a fixed scale
   option instead of per-image min/max.
6. **capi/bindings coverage** (capi, bindings). `resample`, `pitchF0`,
  `StftStream`, `MelFilterbank`, `istft`, core ops through the C API; pitch
  results in the ctypes facade.
7. **audioio capture** (audioio). Record/capture API, callback-style
   stream with ring buffer, WASAPI/CoreAudio parity with the ALSA backend.
8. **Streaming `istft`** (dsp). Inverse counterpart to `StftStream`
   (overlap-add across pushed chunks).

## v1.0 — API freeze (stability release)

Theme: make downstreams able to commit.

- Full public-API audit: every `oa/**` header documented, semantics
  standardized (sample-rate propagation, channel order, units, padding).
- Cross-platform CI: macOS and Windows jobs alongside Linux (incl. the
  sanitize job where supported).
- Packaging: vcpkg port, Homebrew formula, `FetchContent` example project.
- `capi` ABI versioning review (the stable entry point for bindings).
- Documented performance budgets per hot path with CI warning thresholds.

## v1.x — Exploration (not committed)

- **dnn backends**: ONNX Runtime behind `WITH_ORT` (asr/tts/generation
  modules come alive); never in the default build.
- **SIMD kernels**: compile-time-dispatched SSE4/AVX2 for FFT, ACF,
  convolution, mel apply.
- **Spectral reconstruction**: Griffin-Lim and vocoder frontends on top of
  `istft`.
- **Broader analysis**: spectral VAD, SNR estimation, onset/energy
  segmentation beyond RMS.
- **opencv_bridge sync**: audio/video alignment primitives once capture
  exists.

---

## Spikes (research before committing to a design)

| Question | Options | Blocks |
|----------|---------|--------|
| PNG encoder | miniz (MIT) vs stb_image_write (MIT/PD) vs hand-rolled inflate | v0.9 imwrite |
| GUI backend for `imshow` | X11 via dlopen (in-tree) vs headless-first (render + PNG, no window) | v0.9/v1.0 highgui |
| Multi-channel STFT | stay mono-mixdown vs per-channel spectra API | v0.9 dsp |
| Thread pool vs fork-join | pool scope (process-wide?) and nested-parallel policy | v0.9 core |

## Non-goals (deliberate, not gaps)

- Exceptions as the primary error path (`Status`/`StatusOr` stays).
- `InputArray`/`OutputArray`-style polymorphic argument wrappers.
- GPU/OpenCL/CUDA execution layers (revisit only on real demand).
- GPL/LGPL dependencies, in any build configuration.

## Maintenance rules

- Releases follow `research/` + `docs/` conventions: bump version config,
  annotated tag, CHANGELOG fold-in.
- Performance-affecting PRs include before/after numbers from the benchmark
  harness against the same clip.
- This file is updated at each release: move done items to a short
  "landed" list, re-triage the rest.
