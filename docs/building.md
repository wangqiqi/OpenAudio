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
| `WITH_FLAC` | `OFF` | FLAC decode/encode in `audiocodecs` (BSD-3 libFLAC); set `FLAC_ROOT` or install `libflac-dev` |
| `WITH_OPUS` | `OFF` | Opus decode/encode in `audiocodecs` (BSD-3 libopus); set `OPUS_ROOT` or install `libopus-dev` |
| `OPENAUDIO_CAPI_SHARED` | `ON` | Build `liboa_capi` as shared (ctypes / bindings) |

### Fail-closed verification scripts

- `scripts/verify_optional_codec.py {flac|opus}` — configures a dedicated
  `build-flac/` / `build-opus/` tree with the matching `WITH_*` option and runs
  the audiocodecs tests; exits non-zero with install guidance when the dev
  package is missing.
- `python3 scripts/verify_real_models.py --suite whisper|silero-vad` — builds
  the ORT stack (pinned 1.26.0, cached under `~/.cache/openaudio`) and runs the
  real-model suites against bundles under `OPENAUDIO_ASR_MODEL_DIR` /
  `OPENAUDIO_VAD_MODEL_DIR` (default `/data/models`).
- `python3 scripts/check_msan_job.py` — structural check that `ci.yml` still
  carries the MSan job with both `-fsanitize=memory` and the MSan-instrumented
  libc++ acquisition step (a plain MSan build false-positives wholesale without
  the instrumented libc++). Runs as a CI step in the default job; needs `pyyaml`.

On Linux, building `highgui` needs the X11 development headers (`libx11-dev`) for the `imshow` backend; the library still loads `libX11.so.6` with `dlopen` at runtime.

### ONNX Runtime version

`WITH_ONNXRUNTIME` links the ORT C++ runtime from `ONNXRUNTIME_ROOT` at build
time. The ORT C++ API has broken ABI across releases, and a header/lib version
mismatch fails silently (undefined behaviour), not at configure time:

- **Tested with ORT 1.26.0** (full prebuilt Linux x64 package). That is the
  version the `asr` whisper-tiny path and `oa_test_dnn` are validated against
  (all SPRINT dnn/ASR work ran on it); other versions are unverified — pin
  `ONNXRUNTIME_ROOT` to a 1.26.x release unless you can re-run the tests
  against your copy.
- The first `Session::load` prints the linked runtime version to stderr
  (`dnn::onnxruntime: runtime version ...`) — it fires when the load
  creates the shared ORT env, i.e. before the model session is built, and
  only once per process. If that line disagrees with the headers you
  compiled against, stop and realign — that mismatch is the UB case above.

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
