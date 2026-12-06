# Third-party dependencies

**Policy:** implement in-tree first. Vendor here only when necessary (see `research/comparisons/cpp_audio_libs_mit.md`).

Allowed licenses: public domain, MIT, MIT-0.

| Dependency | When | Module | Notes |
|------------|------|--------|-------|
| *(none)* | default algorithm build | — | WAV + DFT + Mel are in-tree |
| **miniaudio** | `WITH_MINIAUDIO=ON` (default) | `audiocodecs`, `audioio` | Device I/O + MP3/FLAC/OGG decode; single TU `miniaudio_impl.cpp` |
| ONNX Runtime | `WITH_ONNXRUNTIME=ON` | `dnn` | Required class of dep — behind `oa::dnn` |
| muFFT / r8brain | optional | `dsp` | Only if built-in FFT/resample is too slow |
| stb | optional | `highgui` | PNG; PPM already in-tree |

Public OpenAudio headers must not include third-party headers.
