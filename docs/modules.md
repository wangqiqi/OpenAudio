# Modules overview

Headers live under `modules/<name>/include/oa/<name>/`.

| Module | Namespace | Highlights |
|--------|-----------|------------|
| `core` | `oa` | `AudioBuffer`, `AudioFormat`, `Spectrogram`, `Image`, `Status` |
| `dsp` | `oa::dsp` | `resample`, `stft`, windows |
| `audiocodecs` | `oa::audiocodecs` | `read` / `write` (WAV) |
| `audioio` | `oa::audioio` | `AudioPlayer`, `AudioCapture`, `play` |
| `features` | `oa::features` | `melSpectrogram`, `mfcc` |
| `analysis` | `oa::analysis` | `vadEnergy`, `speechSegments`, `pitchF0` |
| `highgui` | `oa::highgui` | `play`, `renderWaveform` / Mel, `imwrite` (PPM) |
| `dnn` | `oa::dnn` | `Session`, `InferenceBackend` (null until ORT) |
| `asr` / `tts` / `generation` | `oa::asr` … | Task stubs (`NotImplemented`) |

Enable with `OPENAUDIO_BUILD_LIST` or `BUILD_oa_<name>=ON`. Dependencies are expanded automatically (e.g. `features` ⇒ `dsp` + `core`).
