# Building OpenAudio

## Requirements

- CMake ≥ 3.16
- C++17 compiler (GCC / Clang / MSVC)
- Optional runtime:
  - **Linux**: `libasound2` for `audioio`
  - **Windows / macOS**: system audio frameworks (linked automatically)

## Configure

Use a **single** out-of-tree directory named `build/` (do not create `build_v*` trees).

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
| `OPENAUDIO_BUILD_LIST` | `core,dsp,audiocodecs,features` | Comma-separated modules (deps auto-pulled) |
| `BUILD_oa_<module>` | from list | Per-module on/off |
| `BUILD_OA_TESTS` | `ON` | Module unit tests + `tests/` integration |
| `BUILD_OA_SAMPLES` | `ON` | Build `samples/<module>/` |
| `OPENAUDIO_SAMPLES_LIST` | `all` | Sample groups: `all` or `core,dsp,features,...` |
| `BUILD_oa_sample_<name>` | `ON` | Per-sample toggle |
| `BUILD_oa_world` | `OFF` | Aggregate INTERFACE target |
| `WITH_OPENCV` | `OFF` | Build `opencv_bridge` (`Image`/`Spectrogram`/`AudioBuffer` ↔ `cv::Mat`) |
| `OPENAUDIO_CAPI_SHARED` | `ON` | Build `liboa_capi` as shared (ctypes / bindings) |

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
