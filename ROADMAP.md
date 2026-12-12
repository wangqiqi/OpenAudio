# ROADMAP

OpenAudio mirrors OpenCV's engineering model (modules + `BUILD_LIST` + core
types + highgui) for speech/audio. This file lays out where the project goes
next. Versions are **themes, not dates**; items move between versions as
reality dictates.

Status reference point: **v1.1.0 released** — the API freeze is cut, and
v1.0.1 and v1.1.0 have shipped on top of it. The v0.8 and v0.9 themes
(performance, streaming, primitives, runtime ergonomics), the v1.0
pre-freeze work, and the first v1.x exploration round are all merged and
tagged; see the landed lists below and the CHANGELOG. Next stop: the
re-triaged v1.x section — the next exploration round.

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
  `read()`, 24-bit write.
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
CHANGELOG, and the templates track the current release archive (v1.1.0
as of `8141253`).

- ~~Full public-API audit~~ **Done**: `docs/api-conventions.md` collects
  the semantics (errors, units, sample-rate/channel propagation, framing,
  determinism, naming, header hygiene) with a per-header index of the
  public surface; a missing-comment sweep left one gap, now closed.
- ~~Cross-platform CI~~ **Done — live**: six jobs per push — Linux
  (default build + Python smoke, `WITH_OPENCV`, ASan+UBSan, benchmark),
  macOS (CoreAudio backend compiles; device test soft-skips headless)
  and Windows (MSVC). The toolchain friction flagged at drafting was
  tuned through the v1.0.0 → v1.1.0 releases.
- ~~Packaging~~: `examples/consumer` verifies the `FetchContent` /
  `find_package` flow end to end (and flushed out the CMAKE_SOURCE_DIR
  anchoring that broke subproject consumption — fixed); vcpkg and Homebrew
  templates under `packaging/` track the current release archive (REF/
  sha256 filled per release — v1.1.0 as of `8141253`); the ports were
  submitted upstream (CHANGELOG 1.0.0).
- ~~`capi` ABI versioning~~ **Done**: `OA_CAPI_ABI_VERSION` (currently 1),
  `OA_CAPI_ABI_AT_LEAST(n)`, `oa_abi_version()` at runtime; append-only
  contract documented in the status header and docs/capi.md.
- ~~Documented performance budgets~~ **Done**: `oa_bench_dsp` prints the
  ceiling next to every measurement; rows past it come out as OVER and the
  CI benchmark job surfaces them as step-summary warnings (not a gate).

## v1.x — Exploration (not committed)

Grouped by theme; nothing here is scheduled. Small items may be pulled
forward opportunistically. **Cleared as of v1.1.0** — every item below
has landed or resolved itself; the section awaits re-triage for the next
exploration round.

**C API surface**

- ~~Bring the C++-only surface to C~~ **Done** (behind the established
  options-struct pattern): the filter family, spectral descriptors +
  `delta`, `fbank` / `power_to_db` / `cmvn` / MFCC, thread controls,
  `oa_audio_clone`, 16/24/32-bit `oa_write_wav_bits`, mel
  `win_length` / `window` / `center` / band options, multichannel
  `oa_stft_channels` / `oa_istft_channels`, `oa_griffin_lim`,
  `oa_time_stretch` / `oa_pitch_shift` — all C-tested with values, bound
  in ctypes, asserted in the smoke. What remains C++-only is the
  deprecation-free core (`StftStream` increment API surface grows only as
  needed) and anything still moving.

**Language bindings**

- ~~ctypes coverage for the new C handles~~ **Done**: `oa_ops_*`, complex
  STFT/istft and the `oa_stft_stream` / `oa_istft_stream` handles are all
  bound (with copy / zero-copy results), alongside `oa_write_wav`,
  `oa_audio_create` and a real `speech_segments(vad)` — pinned by a
  value-asserting smoke, which also flushed out `Audio.data()` having
  wrapped the handle rather than the sample storage.

**Codecs / formats**

- ~~Palette PNGs from `imwrite` when the image has at most 256 colours~~
  **Done — v1.0.1**: one index byte per pixel instead of three, with a
  `PLTE` chunk and both filter strategies on the index rows; the indexed
  stream is only used when it (plus the palette) beats truecolor. Gallery
  shrinks without a pixel changing: mel 66 KB → 47 KB (CHANGELOG 1.0.1).

**Signal processing**

- ~~SIMD kernels~~ **Landed (AVX2 + scalar fallback)**: runtime AVX2 for
  FIR, the FFT magnitude loop, the FFT butterflies (per-stage twiddle
  tables, bit-identical to scalar) and mel apply; `OA_DISABLE_SIMD=1`
  forces the scalar path everywhere. The ACF inverse unpack/power kernels
  were measured neutral (0.95–1.02x) and stay scalar — the FFTs dominate
  that path. Bench on the 38.5 s clip (medians of five interleaved
  rounds): stft 1.23x, melSpectrogram 1.19x, mfcc 1.21x, pitchF0 1.23x
  (see CHANGELOG 1.1.0). Non-x86 SIMD is out of scope — the promise
  is AVX2 + scalar fallback.
- ~~Time-scale modification beyond the safe 0.5-2x range and on strongly
  polyphonic material~~ **Landed (WSOLA)**: the transient lock now covers the
  whole slow-down side and the analysis position never rewinds into an
  already-played attack (0.25x no longer repeats transients), and
  transient-aware window switching keeps attacks sharp at speed-up (no more
  dilution at an analysis-window edge). Clean to 0.25x~3x on click trains,
  dual partials and real music (goldberg integration test); `pitch_shift`
  spot-checked at ±2 octaves. A phase-locked vocoder stays an optional second
  engine behind the same signature, should rates outside this range ever need
  to sound clean.

**Analysis breadth**

- ~~`pitchF0` octave robustness at low F0~~ **Resolved as a bug, not a
  tuning gap.** The 13-20 % octave-error rate recorded here was measured
  while `real_autocorrelation` still leaked the previous call's samples
  into its shared workspace (`bb619e1`). With that fixed, the ~103 Hz
  speaker in `sample-speech-noisy.wav` sits at 0.5-1 % octave errors under
  the default 640-frame window and 0.2 % with 2048 (frame-by-frame and
  median-smoothed against a long-window reference, default and demo
  options alike). The default stays at 640 — 2048 would start rejecting
  clips shorter than 128 ms — and the long window remains one
  `opt.frame_length` away.

**Known issues**

- ~~`oa_test_dsp` under ASan+UBSan hangs once~~ **Root-caused and fixed.**
  Not a shutdown or nesting problem: `parallel_for` had two accounting
  races in `core/parallel.cpp`. The chunk count was incremented after
  enqueue (a worker snatching the only chunk before the count landed
  dropped `pending` one short — the caller then waited forever), and the
  completion count was decremented before `done_cv.notify_all()`, so the
  caller could return and destroy the frame's sync objects while a worker
  was still inside glibc's broadcast, which futex-waits for a waiter group
  to drain — on a cv that no longer existed. Fixed by counting before
  enqueue and notifying before the decrement; a 20 000-call stress test
  pins both in `test_core`.

**Platform backends**
- ~~`imshow` window backend~~ **Done** (Linux): Xlib via `dlopen`, headless reports `NotImplemented` — `research/decisions/imshow-backend.md`.
- ~~dnn backend~~ **Backend done**: ONNX Runtime behind `WITH_ONNXRUNTIME`
  (private `.cpp`, never in the default build) — `Session` loads and runs
  ONNX models; the asr/tts/generation task APIs still need real models.
- ~~opencv_bridge sync~~ **Done**: `frame_to_sample` / `sample_to_frame` /
  `frame_to_microseconds` / `audio_slice_for_frames` (`sync.hpp`).

---

## Spikes (research before committing to a design)

| Question | Status / Options | Blocks |
|----------|------------------|--------|
| PNG encoder | **Resolved**: in-tree deflate encoder with two whole-image filter strategies (`highgui/deflate.cpp`, `research/decisions/png-filter-selection.md`); palette PNGs shipped in v1.0.1 | — |
| Thread pool vs fork-join | **Resolved**: persistent pool shipped; default serial, nested parallel degenerates gracefully | — |
| GUI backend for `imshow` | **Resolved**: X11 via `dlopen` (in-tree, no link dependency); headless reports `NotImplemented` — see `research/decisions/imshow-backend.md` | — |
| Multi-channel STFT | **Resolved**: per-channel `stft_channels` / `stft_complex_channels` / `istft_channels` (vector of spectra; mono path untouched) — see `research/decisions/multichannel-stft.md` | — |
| Time-stretch / pitch-shift | **Resolved**: WSOLA shipped as `time_stretch` / `pitch_shift`; the phase vocoder lost on timbre and on polyphonic material — see `research/decisions/time-stretch.md` and `research/spikes/time_stretch.py` | — |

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
