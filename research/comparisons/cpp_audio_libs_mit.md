# Dependency Policy & MIT Library Notes

## Policy: in-tree first

OpenAudio prefers **implementing algorithms in this repo**. Third-party code is only pulled when it is clearly not worth reinventing.

| Layer | Default | Third-party only if… |
|-------|---------|----------------------|
| `core` / `features` / `analysis` | In-tree | Never (features are the product) |
| `dsp` (FFT, resample, window) | In-tree | Proven large win + MIT (e.g. muFFT, r8brain) behind optional `WITH_*` |
| `audiocodecs` | In-tree WAV | Compressed formats later via small `dr_*` or custom — **not** full miniaudio |
| `audioio` | In-tree OS backends | Linux ALSA (`dlopen`), Windows WASAPI, macOS CoreAudio AudioQueue |
| `highgui` | In-tree PPM and PNG (own deflate encoder) | — |
| **`dnn`** | **Never reimplement** | External runtime (ONNX Runtime, …) via compatibility layer |
| `asr` / `tts` / `generation` | Pipelines in-tree | Models + weights external; inference only through `dnn` |

Hard rules:

1. Default `OPENAUDIO_BUILD_LIST` builds with **zero vendored amalgamation**.
2. Any new 3rdparty must be public domain / MIT / MIT-0 and mapped to one module.
3. Public headers never `#include` third-party types (ABI/API stay ours).

## Why not miniaudio

miniaudio is PD/MIT-0 and popular, but it is a ~90k-line amalgamation (docs + every OS backend + codecs + engine).
Nothing in it is irreplaceable for OpenAudio; we implement WAV + ALSA ourselves and keep the tree readable.

## Why a DNN compatibility layer — yes

You cannot ship a training/inference engine in-tree. `modules/dnn` is a thin facade (`Session` / `Tensor` / backends); task modules never include ORT headers.

## Reference libraries (optional / avoided)

| Library | License | Role vs OpenAudio |
|---------|---------|-------------------|
| [dr_mp3](https://github.com/mackron/dr_libs) / dr_flac | Public domain | Small optional compressed decode if product needs it |
| [r8brain-free-src](https://github.com/avaneev/r8brain-free-src) | MIT | Optional HQ resample |
| muFFT | MIT | Optional faster FFT |
| libsndfile | LGPL | Do not default-link |
| aubio / Essentia / FFTW | GPL-family | Do not default-link |

## Practical stack

```text
In-tree: WAV + linear resample + STFT + Mel/MFCC
         + audioio (ALSA / WASAPI / CoreAudio) + highgui PPM
Optional later: dr_mp3, ONNX Runtime (via oa::dnn only)
```
