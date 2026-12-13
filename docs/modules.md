# Modules overview

Headers live under `modules/<name>/include/oa/<name>/`.

| Module | Namespace | Highlights |
|--------|-----------|------------|
| `core` | `oa` | `AudioBuffer` (Mat-style copies + `view_shared` ROI), buffer ops, `parallel_for` / `setNumThreads`, `Status`/`StatusOr` |
| `dsp` | `oa::dsp` | FFT-based `stft` / `stft_complex` / `istft`, per-channel `stft_channels` / `stft_complex_channels` / `istft_channels`, `griffin_lim` (rebuild audio from magnitudes), `time_stretch` / `pitch_shift` (WSOLA), `StftStream` / `IstftStream`, anti-aliased `resample`, `real_autocorrelation`, filter family (biquads/FIR/FFT convolve) |
| `audiocodecs` | `oa::audiocodecs` | `read` / `write` (WAV: 8/16/24/32-bit float, EXTENSIBLE, streaming) |
| `audioio` | `oa::audioio` | `AudioPlayer`, `AudioCapture`, `play` (ALSA via dlopen) |
| `features` | `oa::features` | `melSpectrogram`, `mfcc`, spectral descriptors, linear fbank, dB/CMVN helpers, `MelFilterbank` |
| `analysis` | `oa::analysis` | `vadEnergy`, `vadSpectral` (level + periodicity), `speechSegments`, `energyValleys` (energy-valley boundary candidates, `ValleyOptions`), `pitchF0` (FFT-ACF), `estimateSnr`, `nonsilentSegments`, `detectOnsets` |
| `highgui` | `oa::highgui` | `play`, `renderWaveform` / Mel, `imwrite` (PNG/PPM) |
| `gui` | `oa::gui` | message-driven widgets (`Button` / `Slider` / `WaveformView` / `AnnotationLayer`), `App` runtime, headless `RasterSurface`, annotation persistence (v1 format) — see [gui.md](gui.md) |
| `dnn` | `oa::dnn` | `Session`, `InferenceBackend`; ONNX Runtime backend behind `WITH_ONNXRUNTIME`, null backend otherwise |
| `asr` | `oa::asr` | `transcribe` — whisper-tiny end-to-end via `oa::dnn` (real ONNX model, `WITH_ONNXRUNTIME`); `Recognizer` loads the model once for repeated `transcribe` |
| `tts` / `generation` | `oa::tts` / `oa::generation` | Task stubs (`NotImplemented`) |
| `capi` | `oa` (C ABI) | Opaque-handle C facade over core/audiocodecs/dsp/features/analysis (`oa/capi/*.h`); shared or static via `OPENAUDIO_CAPI_SHARED` |
| `opencv_bridge` | `oa::opencv_bridge` | Optional `Image`/`Spectrogram`/`AudioBuffer` ↔ `cv::Mat` (`-DWITH_OPENCV=ON`) |

Enable with `OPENAUDIO_BUILD_LIST` or `BUILD_oa_<name>=ON`. Dependencies are expanded automatically (e.g. `features` ⇒ `dsp` + `core`).
