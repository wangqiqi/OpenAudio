# Third-party dependencies

**Policy:** implement in-tree first. Vendor here only when necessary (see `research/comparisons/cpp_audio_libs_mit.md`).

Allowed licenses: public domain, MIT, MIT-0.

| Dependency | When | Module | Notes |
|------------|------|--------|-------|
| *(none)* | default build | — | WAV + DFT + Mel are in-tree |
| ONNX Runtime | `WITH_ONNXRUNTIME=ON` | `dnn` | **Required class of dep** — never reimplement; hide behind `oa::dnn` |
| miniaudio / dr_libs | optional | `audiocodecs` / `audioio` | Only if MP3/FLAC or device I/O needed |
| muFFT / r8brain | optional | `dsp` | Only if built-in FFT/resample is too slow |
| stb | optional | `highgui` | PNG; PPM already in-tree |

Public OpenAudio headers must not include third-party headers.
