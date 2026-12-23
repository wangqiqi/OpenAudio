# AGENTS.md — OpenAudio

MIT-licensed, OpenCV-style **C++17** speech/audio library. Prefer small, focused diffs; match existing module layout.

## Hard rules

1. **In-tree first.** Do not vendor a third-party for algorithms we can own (`dsp`, `features`, WAV I/O, ALSA via `dlopen`). See `3rdparty/README.md`; library comparisons live in maintainer-local records, and shipped design decisions are summarized in `docs/decisions.md`.
2. **License:** default stack must stay **public domain / MIT / MIT-0**. No GPL/LGPL in the default build. Test media: CC0 / public domain only (`samples/testdata/`).
3. **Public ABI:** headers under `modules/*/include/oa/**` must **never** `#include` third-party headers or leak third-party types.
   **Exception:** optional `modules/opencv_bridge/include/oa/opencv_bridge/**` may include OpenCV (`WITH_OPENCV`); it must **not** be pulled into the generated `oa/oa.hpp` umbrella.
4. **DNN:** never reimplement an inference engine. `modules/dnn` is a **compat layer** (`Session` / `Tensor` / backends). `asr` / `tts` / `generation` talk only to `oa::dnn`, not to ORT (or other runtime) headers.
5. **Ignore build trees:** `build/` for the default tree; gitignored `build-*/`
   auxiliaries are fine. Never commit either.
6. **Decision/spike records stay out of the repo.** They live in `.growing/research/` (gitignored, never published); do not `git add` a `research/` tree and do not link these records from public-facing docs (`README.md`, `docs/`) — cite the shipped behavior via `docs/` + CHANGELOG instead.

## Architecture

```text
modules/<name>/{include/oa/<name>/, src/, CMakeLists.txt}
tests/{unit,integration}/      # all automated tests
samples/<module>/              # on-demand demos (OPENAUDIO_SAMPLES_LIST)
samples/testdata/              # CC0 fixtures shared by samples + tests
cmake/OpenAudioOptions.cmake
cmake/OpenAudioModule.cmake
cmake/OpenAudioSamples.cmake
3rdparty/                      # optional vendors only
docs/
```

- Namespace: `oa` (and `oa::<module>` where used).
- Targets: `oa_<name>` with alias `OpenAudio::<name>`.
- Core types: `oa::AudioBuffer` (float32 interleaved ≈ `[-1,1]`), `oa::Status` / `oa::StatusOr<T>`, `oa::AudioFormat`.
- Umbrella header is **generated** into the build tree (`oa/oa.hpp`) — do not hand-edit a checked-in copy.

### Module graph (keep deps honest in `OpenAudioOptions.cmake`)

| Module | Role | Depends on |
|--------|------|------------|
| `core` | buffer, status, types | — |
| `dsp` | resample, STFT, window | `core` |
| `audiocodecs` | file I/O (WAV/MP3/OGG in-tree; FLAC/Opus via `WITH_*`) | `core` |
| `audioio` | device I/O (ALSA/WASAPI/CoreAudio) | `core` |
| `features` | Mel, MFCC | `dsp`, `core` |
| `highgui` | play + viz | `audioio`, `features`, … |
| `analysis` | VAD, F0, … | `dnn`, `features`, … |
| `annotation` | speech annotation model + JSON/TextGrid/RTTM/CTM I/O | `core` |
| `gui` | message-driven widgets + annotation editor + X11 window backend (`run_x11`, dlopen, headless-safe) | `annotation`, `core` |
| `dnn` | inference compat layer | `core` |
| `asr` / `tts` / `generation` | task APIs | via `dnn` + `analysis` (asr VAD) + features/dsp as listed |
| `capi` | C ABI facade (`oa/capi/*.h`) for bindings | `features`, `audiocodecs`, … |
| `opencv_bridge` | optional `Image`/`Spectrogram`/`AudioBuffer` ↔ `cv::Mat` | `core` (+ OpenCV) |

Default `OPENAUDIO_BUILD_LIST`: `core,annotation,dsp,audiocodecs,features,analysis,capi,gui`
(deps auto-expand: `analysis` pulls in `dnn`).

**Core data:** `oa::AudioBuffer` (PCM) is the Mat-analogue; `Spectrogram` for features; `Image` for viz only.

**C API:** public headers under `modules/capi/include/oa/capi/` (pure C, opaque handles). Do not put C++ types in those `.h` files. Bindings go through `capi`, not `modules/*/include/**/*.hpp`.

**internal/ shared tree:** repo-level `internal/oa_internal/` holds cross-module internal headers (e.g. `atomic_write.hpp`, `x11_dlopen.hpp`). Admission requires **all three**: consumed by ≥2 modules, converging ≥2 identical implementations, and no public/third-party dependency. Headers there are **not installed**, never surface under `modules/*/include/oa/**`, and are consumed only via each module's PRIVATE `target_include_directories` — no cross-module target links.

**OpenCV:** default build has **no** OpenCV dependency. Opt in with `-DWITH_OPENCV=ON` (adds `opencv_bridge`).

## Build & test

```bash
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features
cmake --build build -j
ctest --test-dir build --output-on-failure

./build/samples/features/read_mel samples/testdata/speech/sample-speech-short.wav
```

New module checklist:

1. Add to `OA_ALL_MODULES` + `OA_DEPS_<name>` in `cmake/OpenAudioOptions.cmake`.
2. `add_subdirectory` gated by `BUILD_oa_<name>` in root `CMakeLists.txt`.
3. Use `oa_add_module(...)` in `modules/<name>/CMakeLists.txt`.
4. Headers: `modules/<name>/include/oa/<name>/...hpp`.
5. Add tests under `tests/unit/`; use `samples/testdata/` for real audio.

## Code style

- C++17, no compiler extensions; keep APIs header-light.
- Errors via `Status` / `StatusOr` — avoid naked `bool` + out-params for fallible I/O.
- Snake_case files; types `PascalCase`; functions/methods `snake_case`.
- Do not add heavy frameworks (GTest, etc.) unless the repo already uses them — match neighboring tests.
- Docs for humans: `README.md` / `docs/`. Policy depth: local-only `.growing/research/` and `3rdparty/README.md`.

## Do / Don’t

| Do | Don’t |
|----|--------|
| Extend in-tree WAV / Mel / STFT | Default-link libsndfile, FFTW, aubio, Essentia |
| Optional `WITH_*` behind private `.cpp` | Expose ORT / decoder types in `include/oa/**` |
| Reuse `samples/testdata/` + update `SHA256SUMS` | Commit random copyrighted clips or huge corpora |
| Keep commits focused; ask before git commit/push | Rewrite unrelated modules “while here” |

## When unsure

Read `README.md`, `3rdparty/README.md`, `samples/testdata/README.md`, then the nearest module’s headers — follow those patterns before inventing new ones.
