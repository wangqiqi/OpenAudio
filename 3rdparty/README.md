# Third-party dependencies

**Policy:** implement in-tree first. Vendor only when something cannot reasonably be rewritten
(e.g. ONNX Runtime for `dnn`).

| Dependency | When | Module | Notes |
|------------|------|--------|-------|
| *(none)* | default | `audioio` | **Linux ALSA** / **Windows WASAPI** / **macOS CoreAudio** — all in-tree |
| dr_mp3 | default (vendored) | `audiocodecs` | MP3 decode; public domain / MIT-0. Vendored in-tree PD **≠** external dependency; pinned `dr_libs` master@`dfbebc36e7a1` (v0.7.5, 2026-11-26); compiled in `modules/audiocodecs/src/mp3_io.cpp`, never in public headers |
| stb_vorbis | default (vendored) | `audiocodecs` | Ogg Vorbis decode (self-contained, no libogg); public domain / MIT. Vendored in-tree; pinned `stb` master@`21866938dc82` (v1.25, 2026-12-11); compiled in `modules/audiocodecs/src/ogg_io.cpp`, never in public headers |
| libFLAC | optional `WITH_FLAC` | `audiocodecs` | FLAC decode/encode; **BSD-3** (library only — upstream GPL tools & GFDL docs are not used). An external dependency only in WITH_FLAC builds; the default build stays zero-dependency. Linked only in `modules/audiocodecs/src/flac_io.cpp` |
| libopus | optional `WITH_OPUS` | `audiocodecs` | Opus decode/encode; **BSD-3**. External dependency only in WITH_OPUS builds; default build stays zero-dependency. The .opus Ogg container layer is in-tree (`modules/audiocodecs/src/opus_io.cpp`, minimal Ogg-Opus demux — chosen over opusfile to avoid adding libogg as a second external dependency) |
| *(remaining: in-tree)* | default | `audiocodecs` | WAV read/write in-tree; OGG/FLAC/Opus land in later tasks (`WITH_FLAC` / `WITH_OPUS`) |
| OpenCV | optional `WITH_OPENCV` | `opencv_bridge` | `cv::Mat` convert only; not on default path |
| ONNX Runtime | optional | `dnn` | Inference runtime |
| muFFT / r8brain | optional | `dsp` | Faster FFT / HQ resample if needed |

Public OpenAudio headers must not include third-party headers (exception: `oa/opencv_bridge/**` when enabled).
