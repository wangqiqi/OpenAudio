# Third-party dependencies

**Policy:** implement in-tree first. Vendor only when something cannot reasonably be rewritten
(e.g. ONNX Runtime for `dnn`).

| Dependency | When | Module | Notes |
|------------|------|--------|-------|
| *(none)* | default | `audioio` | **Linux ALSA** / **Windows WASAPI** / **macOS CoreAudio** — all in-tree |
| *(none)* | default | `audiocodecs` | In-tree WAV |
| OpenCV | optional `WITH_OPENCV` | `opencv_bridge` | `cv::Mat` convert only; not on default path |
| ONNX Runtime | optional | `dnn` | Inference runtime |
| muFFT / r8brain | optional | `dsp` | Faster FFT / HQ resample if needed |

Public OpenAudio headers must not include third-party headers (exception: `oa/opencv_bridge/**` when enabled).
