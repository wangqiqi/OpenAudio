# Samples

OpenCV-style examples, **grouped by module**. Only groups listed in
`OPENAUDIO_SAMPLES_LIST` (and whose modules are enabled) are built.

```bash
# Build all samples for currently enabled modules
cmake -S . -B build -DBUILD_OA_SAMPLES=ON -DOPENAUDIO_SAMPLES_LIST=all

# Only features + analysis demos
cmake -S . -B build -DOPENAUDIO_SAMPLES_LIST=features,analysis

# Disable one sample
cmake -S . -B build -DBUILD_oa_sample_play_mel=OFF
```

Binaries land in `build/samples/<group>/` (or flat under `build/samples/` depending on generator) with names like `buffer_basics`, `read_mel`, …

| Group | Samples |
|-------|---------|
| `core` | `buffer_basics`, `buffer_ops` (arithmetic, channels, ROI, parallel) |
| `dsp` | `resample_stft`, `filters_demo` (biquad/FIR/FFT conv, ACF), `stream_roundtrip` (stft_complex→istft, streaming, per-channel stereo), `griffin_lim_demo` (rebuild audio from magnitudes), `time_stretch_demo` (WSOLA tempo / pitch shift) |
| `audiocodecs` | `wav_roundtrip` (16/24/32-bit roundtrip), `wav_formats` (decode any supported file: wav/mp3/ogg[/flac/opus] → PCM summary) |
| `features` | `read_mel`, `mfcc_print`, `spectral_features` (descriptors, fbank/dB/CMVN) |
| `analysis` | `analyze_speech` |
| `audioio` | `play_tone`, `capture_playback` (record → playback; soft-skip headless) |
| `highgui` | `render_gallery` (renders the README gallery into `docs/images/`), `play_mel` (renders + PPM/PNG) |
| `dnn` | `session_stub` |
| `asr` | `transcribe_wav` (whisper-tiny transcription; needs a model bundle via `OPENAUDIO_ASR_MODEL_DIR`) |
| `gui` | `player` (playback + waveform/transport window, `--window`; headless renders a frame), `annotator` (VAD/ASR pre-label → interactive editor → JSON/TextGrid/RTTM/CTM export) |
| `capi` | `hello_c`, `hello_dsp` (ops, stft→istft, streaming handle) |

Media: [`testdata/`](testdata/README.md) (also used by `tests/` through `OA_TESTDATA_DIR`).
