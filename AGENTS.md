# AGENTS.md — OpenAudio

MIT-licensed, OpenCV-style **C++17** speech/audio library. Prefer small, focused diffs; match existing module layout.

## Hard rules

1. **In-tree first.** Do not vendor a third-party for algorithms we can own (`dsp`, `features`, WAV I/O, ALSA via `dlopen`). See `3rdparty/README.md` and `research/comparisons/cpp_audio_libs_mit.md`.
2. **License:** default stack must stay **public domain / MIT / MIT-0**. No GPL/LGPL in the default build. Test media: CC0 / public domain only (`testdata/`).
3. **Public ABI:** headers under `modules/*/include/oa/**` must **never** `#include` third-party headers or leak third-party types.
4. **DNN:** never reimplement an inference engine. `modules/dnn` is a **compat layer** (`Session` / `Tensor` / backends). `asr` / `tts` / `generation` talk only to `oa::dnn`, not to ORT (or other runtime) headers.
5. **Ignore build trees:** `build/`, `build_*/` — never commit them.

## Architecture

```text
modules/<name>/{include/oa/<name>/, src/, test/, CMakeLists.txt}
cmake/OpenAudioOptions.cmake   # BUILD_LIST + OA_DEPS_*
cmake/OpenAudioModule.cmake    # oa_add_module / umbrella header
3rdparty/                      # optional vendors only
testdata/                      # CC0 fixtures (speech / formats / music / synthetic)
samples/                       # small demos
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
| `audiocodecs` | file I/O (in-tree WAV) | `core` |
| `audioio` | device I/O (in-tree ALSA/`dlopen`) | `core` |
| `features` | Mel, MFCC | `dsp`, `core` |
| `highgui` | play + viz | `audioio`, `features`, … |
| `analysis` | higher-level analysis | `features`, … |
| `dnn` | inference compat layer | `core` |
| `asr` / `tts` / `generation` | task APIs | via `dnn` + features/dsp as listed |

Default `OPENAUDIO_BUILD_LIST`: `core,dsp,audiocodecs,features`.

## Build & test

```bash
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features
cmake --build build -j
ctest --test-dir build --output-on-failure

# optional desktop path
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,audioio,highgui

./build/samples/read_mel testdata/speech/sample-speech-short.wav
```

New module checklist:

1. Add to `OA_ALL_MODULES` + `OA_DEPS_<name>` in `cmake/OpenAudioOptions.cmake`.
2. `add_subdirectory` gated by `BUILD_oa_<name>` in root `CMakeLists.txt`.
3. Use `oa_add_module(...)` in `modules/<name>/CMakeLists.txt`.
4. Headers: `modules/<name>/include/oa/<name>/...hpp`.
5. Prefer a small `test/` binary; use `testdata/` for real audio, synthetic tones for numeric regression.

## Code style

- C++17, no compiler extensions; keep APIs header-light.
- Errors via `Status` / `StatusOr` — avoid naked `bool` + out-params for fallible I/O.
- Snake_case files; types `PascalCase`; functions/methods `snake_case`.
- Do not add heavy frameworks (GTest, etc.) unless the repo already uses them in that module — match neighboring tests.
- Docs for humans: `README.md`. Policy depth: `research/` and `3rdparty/README.md`. Do not duplicate long essays into this file.

## Do / Don’t

| Do | Don’t |
|----|--------|
| Extend in-tree WAV / Mel / STFT | Default-link libsndfile, FFTW, aubio, Essentia |
| Optional `WITH_*` behind private `.cpp` | Expose ORT / decoder types in `include/oa/**` |
| Reuse `testdata/` + record SHA in `testdata/SHA256SUMS` | Commit random copyrighted clips or huge corpora |
| Keep commits focused; ask before git commit/push | Rewrite unrelated modules “while here” |

## When unsure

Read `README.md`, `3rdparty/README.md`, `testdata/README.md`, then the nearest module’s headers — follow those patterns before inventing new ones.
