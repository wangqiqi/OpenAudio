# Modules overview

Headers live under `modules/<name>/include/oa/<name>/`.

| Module | Namespace | Highlights |
|--------|-----------|------------|
| `core` | `oa` | `AudioBuffer` (Mat-style copies + `view_shared` ROI), buffer ops, `parallel_for` / `setNumThreads`, `Status`/`StatusOr` |
| `dsp` | `oa::dsp` | FFT-based `stft` / `stft_complex` / `istft`, per-channel `stft_channels` / `stft_complex_channels` / `istft_channels`, `griffin_lim` (rebuild audio from magnitudes), `time_stretch` / `pitch_shift` (WSOLA), `StftStream` / `IstftStream`, anti-aliased `resample`, `real_autocorrelation`, filter family (biquads/FIR/FFT convolve) |
| `audiocodecs` | `oa::audiocodecs` | two-level dispatching reader (`FileFormat`, extension + magic sniffing): WAV (8/16/24-bit PCM + float32, EXTENSIBLE, streaming) + AIFF/AIFF-C (in-tree big-endian reader: COMM/SSND, PCM 8/16/24/32-bit, uncompressed `NONE`/`twos`/`sowt` only) + MP3 (vendored dr_mp3) + OGG Vorbis (vendored stb_vorbis) in the default build; FLAC (`WITH_FLAC`) and Opus (`WITH_OPUS`, in-tree Ogg mux/demux) behind optional switches; `EncodeParams` incl. `opus_bitrate_kbps`; `ChunkedReader` pull-based chunked streaming decode (WAV/MP3/OGG via `stream.hpp`) for content past the whole-buffer 1 GiB PCM cap |
| `audioio` | `oa::audioio` | `AudioPlayer`, `AudioCapture`, `play` (ALSA via dlopen) |
| `features` | `oa::features` | `melSpectrogram`, `mfcc`, spectral descriptors, linear fbank, dB/CMVN helpers, `MelFilterbank` — HTK mel scale, no pre-emphasis, unnormalized triangles (interop notes in `mel.hpp`) |
| `analysis` | `oa::analysis` | `vadEnergy`, `vadSpectral` (level + periodicity), `NeuralVad` / `vadNeural` (silero-vad v5 ONNX via `oa::dnn`, external MIT bundle, MANIFEST-checked), `speechSegments`, `energyValleys` (energy-valley boundary candidates, `ValleyOptions`), `pitchF0` (FFT-ACF), `estimateSnr`, `nonsilentSegments`, `detectOnsets` |
| `highgui` | `oa::highgui` | `play`, `renderWaveform` / Mel, `imwrite` (PNG/PPM) |
| `gui` | `oa::gui` | message-driven widgets (`Button` / `Slider` / `WaveformView` / `AnnotationLayer`), `App` runtime, headless `RasterSurface`, X11 window backend (`run_x11`, dlopen, headless-safe), `draw_help_overlay` key-help strip, annotation persistence (v1 format) — see [gui.md](gui.md) |
| `annotation` | `oa::annotation` | speech annotation model + JSON/TextGrid/RTTM/CTM I/O, `annotator` persistence |
| `dnn` | `oa::dnn` | `Session`, `InferenceBackend`, rank-0 scalar tensors; ONNX Runtime backend behind `WITH_ONNXRUNTIME`, null backend otherwise; `bundle.hpp`: `BundleManifest` + `BundleLicensePolicy` (external model-bundle MANIFEST, default-reject license admission) |
| `asr` | `oa::asr` | `transcribe` — whisper-tiny end-to-end via `oa::dnn` (real ONNX model, `WITH_ONNXRUNTIME`); `Recognizer` loads the model once for repeated `transcribe`; `Transcript` carries word/segment timestamps (whisper timestamp tokens + character proportioning); sherpa-onnx zipformer transducer bundles route via the MANIFEST `architecture = sherpa-zipformer-transducer` key; `StreamingRecognizer` adds chunked incremental decoding over streaming zipformer2 bundles (`sherpa-zipformer-streaming`: acceptWaveform / partial / finish / reset); moonshine tiny-en bundles (`architecture = moonshine`) route to the merged cache-branch decoder path |
| `tts` / `generation` | `oa::tts` / `oa::generation` | `tts` synthesizes MANIFEST-bundled piper voices (`piper-vits-1`: phoneme-id layer via `oa::dnn`; `synthesize(text)` runs text → ids → audio through the bundle lexicon + in-tree G2P-lite (D1 route; OOV text is an explicit error); `generation` remains a stub (`NotImplemented`) |
| `capi` | `oa` (C ABI) | Opaque-handle C facade over core/audiocodecs/dsp/features/analysis (`oa/capi/*.h`); shared or static via `OPENAUDIO_CAPI_SHARED` |
| `opencv_bridge` | `oa::opencv_bridge` | Optional `Image`/`Spectrogram`/`AudioBuffer` ↔ `cv::Mat` (`-DWITH_OPENCV=ON`) |

Enable with `OPENAUDIO_BUILD_LIST` or `BUILD_oa_<name>=ON`. Dependencies are expanded automatically (e.g. `features` ⇒ `dsp` + `core`).
