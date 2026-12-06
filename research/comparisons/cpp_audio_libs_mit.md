# Dependency Policy & MIT Library Notes

## Policy: in-tree first

OpenAudio prefers **implementing algorithms in this repo**. Third-party code is only pulled when it is clearly not worth reinventing.

| Layer | Default | Third-party only if… |
|-------|---------|----------------------|
| `core` / `features` / `analysis` | In-tree | Never (features are the product) |
| `dsp` (FFT, resample, window) | In-tree | Proven large win + MIT (e.g. muFFT, r8brain) behind optional `WITH_*` |
| `audiocodecs` | In-tree WAV | MP3/FLAC patent/format surface → miniaudio / dr_* optional |
| `audioio` / `highgui` | Thin in-tree | OS audio / PNG helpers (miniaudio, stb) optional |
| **`dnn`** | **Never reimplement** | Must use an external runtime (ONNX Runtime, …) via **compatibility layer** |
| `asr` / `tts` / `generation` | Pipelines in-tree | Models + weights external; inference only through `dnn` |

Hard rules:

1. Default `OPENAUDIO_BUILD_LIST` builds with **zero mandatory downloads**.
2. Any new 3rdparty must be public domain / MIT / MIT-0 and mapped to one module.
3. Public headers never `#include` third-party types (ABI/API stay ours).

## Why a DNN compatibility layer — yes

You cannot ship a training/inference engine in-tree. Different deployments want different runtimes (ONNX Runtime, OpenVINO, TensorRT, CoreML, custom). So `modules/dnn` is a **thin compatibility layer**, same idea as OpenCV `cv::dnn` backends:

- **Stable OpenAudio API**: `Session` / `Tensor` / `load` / `run`
- **Pluggable backends**: `onnxruntime` (first), later others behind `WITH_ORT` / `WITH_*`
- **Task modules** (`asr`/`tts`/`generation`) only talk to `oa::dnn`, never to ORT headers

Without the layer, every task module would hard-bind to ORT and swapping backends would fork the whole stack.

```text
asr / tts / generation
        │
        ▼
   oa::dnn::Session     ← public, in-tree API (compat layer)
        │
   ┌────┴────┐
   ▼         ▼
 NullBackend  OnnxRuntimeBackend (optional link)
```

What the layer is **not**: a full graph compiler, training, or model zoo.

## Reference libraries (when optional deps are justified)

### Closest “base layer”

| Library | License | Capability |
|---------|---------|------------|
| [miniaudio](https://github.com/mackron/miniaudio) | Public domain or MIT-0 | Decode WAV/MP3/FLAC; encode WAV; device I/O |
| [dr_libs](https://github.com/mackron/dr_libs) | Public domain | `dr_wav` / `dr_flac` / `dr_mp3` |

### Explicit MIT building blocks

| Library | Use |
|---------|-----|
| [r8brain-free-src](https://github.com/avaneev/r8brain-free-src) | High-quality resample (optional upgrade) |
| muFFT / FFTS | Faster FFT (optional upgrade) |

### Common but not “MIT-only” (do not default-link)

| Library | License |
|---------|---------|
| libsndfile | LGPL |
| aubio / Essentia | GPL / AGPL |
| libsoxr / FFTW | LGPL / GPL |
| KissFFT | BSD-3 (permissive, not MIT) |

## Practical stack

```text
In-tree: WAV + resample + STFT + Mel/MFCC + highgui render
Optional: miniaudio (formats/devices), ONNX Runtime (via oa::dnn only)
```
