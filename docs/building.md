# Building OpenAudio

## Requirements

- CMake ≥ 3.16
- C++17 compiler (GCC / Clang / MSVC)
- Optional runtime:
  - **Linux**: ALSA runtime for `audioio` — Debian/Ubuntu package
    `libasound2` (renamed `libasound2t64` from 24.04 on); loaded via
    `dlopen`, so its absence only disables device playback
  - **Windows / macOS**: system audio frameworks (linked automatically)

## Configure

Keep the default tree in `build/`. Auxiliary trees for special configurations
are fine (`build-ort/` for ONNX Runtime, etc.) as long as they stay gitignored
(`build-*/` is covered) — just don't scatter version-suffixed `build_v*` copies.

If `CMAKE_BUILD_TYPE` is not given it defaults to `Release` (and GCC/Clang builds
get `-Wall -Wextra`); pass `-DCMAKE_BUILD_TYPE=Debug` explicitly for a debug build.

```bash
cmake -S . -B build \
  -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,analysis
cmake --build build -j
```

Desktop playback + visualization (reconfigure the same `build/`):

```bash
cmake -S . -B build \
  -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,audioio,highgui,analysis
```

### Important options

| Option | Default | Meaning |
|--------|---------|---------|
| `OPENAUDIO_BUILD_LIST` | `core,annotation,dsp,audiocodecs,features,analysis,capi,gui` | Comma-separated modules (deps auto-pulled) |
| `BUILD_oa_<module>` | from list | Per-module on/off |
| `BUILD_OA_TESTS` | `ON` | Module unit tests + `tests/` integration |
| `BUILD_OA_SAMPLES` | `ON` | Build `samples/<module>/` |
| `OPENAUDIO_SAMPLES_LIST` | `all` | Sample groups: `all` or `core,dsp,features,...` |
| `BUILD_oa_sample_<name>` | `ON` | Per-sample toggle |
| `BUILD_oa_world` | `OFF` | Aggregate INTERFACE target |
| `BUILD_OA_BENCH` | `OFF` | Build `bench/oa_bench_dsp` performance harness |
| `WITH_OPENCV` | `OFF` | Build `opencv_bridge` (`Image`/`Spectrogram`/`AudioBuffer` ↔ `cv::Mat`) |
| `WITH_ONNXRUNTIME` | `OFF` | Build the `dnn` ONNX Runtime backend; set `ONNXRUNTIME_ROOT` to an extracted ORT release (`include/` + `lib/`) |
| `OPENAUDIO_CAPI_SHARED` | `ON` | Build `liboa_capi` as shared (ctypes / bindings) |

On Linux, building `highgui` needs the X11 development headers (`libx11-dev`) for the `imshow` backend; the library still loads `libX11.so.6` with `dlopen` at runtime.

For `WITH_ONNXRUNTIME`, the backend is tested against ORT **1.26.0** (the
release the whisper-tiny ASR path runs on). Keep the `include/` and `lib/`
under `ONNXRUNTIME_ROOT` from the **same** release: the ORT C++ ABI has
broken across releases before, so a header/lib mismatch is undefined
behaviour, not a clean error. On the first model load the backend prints
the linked ORT version to stderr — include that line in bug reports.

## Install

```bash
cmake --install build --prefix /usr/local  # or any staging prefix
```

Installs headers (incl. the generated `oa/oa.hpp` umbrella), the built
module libraries, and CMake package metadata, so downstream projects can use:

```cmake
find_package(OpenAudio CONFIG REQUIRED)
target_link_libraries(app PRIVATE OpenAudio::OpenAudio)  # or OpenAudio::dsp, OpenAudio::features, ...
```

## Run tests

```bash
ctest --test-dir build --output-on-failure
```

See [testing.md](testing.md).

## Samples

See [samples.md](samples.md) and [`../samples/README.md`](../samples/README.md).

```bash
./build/samples/features/read_mel samples/testdata/speech/sample-speech-short.wav
./build/samples/analysis/analyze_speech samples/testdata/speech/sample-speech-short.wav
./build/samples/highgui/play_mel samples/testdata/synthetic/tone_440_16k_mono.wav
```
