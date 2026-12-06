# Third-party dependencies

**Policy:** implement in-tree first. Vendor only when something cannot reasonably be rewritten
(e.g. ONNX Runtime for `dnn`).

| Dependency | When | Module | Notes |
|------------|------|--------|-------|
| *(none for audio I/O)* | default | `audioio` | Linux: in-tree ALSA client via `dlopen(libasound.so.2)` |
| *(none for codecs)* | default | `audiocodecs` | In-tree WAV only |
| ONNX Runtime | `WITH_ONNXRUNTIME=ON` | `dnn` | Inference — never reimplement |
| muFFT / r8brain | optional | `dsp` | Only if built-in FFT/resample is too slow |

Public OpenAudio headers must not include third-party headers.

Removed: vendored **miniaudio** (too large / not irreplaceable). Prefer OS audio APIs and
in-tree codecs; optional small decoders (e.g. `dr_mp3`) only if product needs compressed formats.
