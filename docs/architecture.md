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
 asr / tts / generation        task facades (stubs → pipelines)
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
```
