# Architecture

OpenAudio mirrors OpenCV’s **modules + BUILD_LIST** idea for speech.

## Layers

```text
audiocodecs / audioio          file & device I/O
        │
      core                     AudioBuffer, Image, Status
        │
       dsp                     resample, STFT
        │
    features                   Mel, MFCC
        │
    analysis                   VAD, F0, segments
        │
    highgui                    play + feature images
        │
      dnn                      inference compat layer (optional ORT)
        │
 asr / tts / generation        task facades (asr: whisper pipeline; tts/generation: stubs)
        │
      capi                     C ABI (opaque handles) → bindings/
```

## Data model

- `AudioBuffer`: float32 interleaved PCM ≈ `[-1, 1]`
- `Spectrogram`: row-major `[n_frames, n_bins]`
- `Status` / `StatusOr<T>`: primary error channel (no exceptions for control flow)

## Dependency policy

1. **In-tree first** — WAV, DSP, features, analysis, OS audio backends.
2. **No fat amalgamation** in the default tree (miniaudio was removed).
3. **DNN runtimes** (ONNX Runtime, …) are the main justified third-party class; hide behind `oa::dnn`.
4. Public headers never expose third-party types.

Details: [`../research/comparisons/cpp_audio_libs_mit.md`](../research/comparisons/cpp_audio_libs_mit.md).

## Repository layout

```text
modules/<name>/     OpenCV-style module (include/, src/)
tests/unit/         Per-module unit tests
tests/integration/  Cross-module pipelines
docs/               User & design docs
samples/<module>/   On-demand examples (OPENAUDIO_SAMPLES_LIST)
samples/testdata/   Shared media fixtures (samples + tests)
3rdparty/           Only when unavoidable (currently empty of code)
cmake/              Module macros & options
bindings/           Language bindings (consume capi only)
```

## C API

Thin `extern "C"` facade in `modules/capi/`:

- Headers: `#include <oa/capi/oa.h>`
- Types: `oa_audio`, `oa_status`, `oa_mel` (no C++ in public `.h`)
- Skeleton covers: version, buffer create, WAV read/write, Mel

## OpenCV bridge (optional)

Core type is **`AudioBuffer`**, not `cv::Mat`. For vision interop only:

```bash
cmake -S . -B build -DWITH_OPENCV=ON \
  -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,capi,opencv_bridge
```

```cpp
#include <oa/opencv_bridge/opencv_bridge.hpp>
cv::Mat m = oa::opencv_bridge::spectrogram_to_mat(spec);
cv::Mat a = oa::opencv_bridge::audio_to_mat(buf);
oa::Image img = oa::opencv_bridge::mat_to_image(m);
```

Not included from `oa/oa.hpp`.

