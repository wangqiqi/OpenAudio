# C/C++ Audio Libraries under Strict MIT (or Public Domain)

Strict MIT / public-domain stack for OpenAudio. No LGPL/GPL in the default build.

## Closest “base layer”

| Library | License | Capability |
|---------|---------|------------|
| [miniaudio](https://github.com/mackron/miniaudio) | Public domain or MIT-0 | Decode WAV/MP3/FLAC; encode WAV; resample, mix, capture/playback; single-file |
| [dr_libs](https://github.com/mackron/dr_libs) | Public domain | `dr_wav` / `dr_flac` / `dr_mp3` |

## Explicit MIT building blocks

| Library | Use |
|---------|-----|
| [AudioFile.h](https://github.com/adamstark/AudioFile) | WAV/AIFF I/O (header-only) |
| [r8brain-free-src](https://github.com/avaneev/r8brain-free-src) | High-quality resample |
| [LibXtract](https://github.com/jamiebullock/LibXtract) | Feature analysis (no file I/O) |
| muFFT / FFTS | MIT FFT |

## Common but not “MIT-only”

| Library | License | Notes |
|---------|---------|-------|
| libsndfile | LGPL | File I/O |
| aubio / Essentia | GPL / AGPL | Rich analysis |
| libsoxr / FFTW | LGPL / GPL | Resample / FFT |
| KissFFT | BSD-3 | Permissive, not MIT |

## OpenAudio module mapping

| OpenAudio module | Allowed deps |
|------------------|--------------|
| `audiocodecs` / `audioio` | miniaudio / dr_libs |
| `dsp` | muFFT, r8brain-free-src (or built-in) |
| `dnn` | ONNX Runtime (MIT) |
| `highgui` | stb (public domain) for PNG write |

## Practical stack

```text
miniaudio (I/O/decode) + r8brain or built-in resample + muFFT + in-tree Mel/features
```

If upstream is already PCM, drop decode and keep resample + features + model.
