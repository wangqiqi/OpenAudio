# OpenAudio

MIT-licensed, OpenCV-style C++17 library for speech: codecs, DSP, features, analysis, playback, and ASR (TTS/generation in exploration).

**In-tree first, cross-platform audio I/O** — no vendored miniaudio.

| OS | `audioio` backend |
|----|-------------------|
| Linux | ALSA via `dlopen("libasound.so.2")` |
| Windows | WASAPI (shared mode) |
| macOS | CoreAudio `AudioQueue` |

File codecs: in-tree **WAV** only for now.

## Gallery

Every image below is rendered **by OpenAudio itself** — `highgui::renderSpectrogram` /
`renderMel` / `renderWaveform`, written through the in-tree PNG writer
(`./build/samples/highgui/render_gallery docs/images`):

| Music — Goldberg aria (dB spectrogram) | Linear chirp (dB spectrogram) |
| :------------------------------------: | :---------------------------: |
| ![](docs/images/oa_spectrogram_music.png) | ![](docs/images/oa_spectrogram_chirp.png) |
| **Speech — log-mel** | **Speech — waveform** |
| ![](docs/images/oa_mel_speech.png) | ![](docs/images/oa_waveform_speech.png) |

And the sounds behind the images (CC0 fixtures, playable on GitHub):

**[speech](samples/testdata/speech/sample-speech-short.wav)** · **[music — Goldberg aria](samples/testdata/music/goldberg_aria_10s.wav)** · **[chirp](samples/testdata/synthetic/chirp_16k_mono.wav)**

## Quick start

```bash
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,analysis
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/samples/analysis/analyze_speech samples/testdata/speech/sample-speech-short.wav
```

Desktop playback (same `build/`):

```bash
cmake -S . -B build \
  -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,audioio,highgui,analysis \
  -DOPENAUDIO_SAMPLES_LIST=all
cmake --build build -j
./build/samples/highgui/play_mel samples/testdata/synthetic/tone_440_16k_mono.wav
```

Only build some example groups:

```bash
cmake -S . -B build -DOPENAUDIO_SAMPLES_LIST=features,analysis
```

## Docs & tests

- Roadmap: [`ROADMAP.md`](ROADMAP.md)
- Documentation: [`docs/`](docs/README.md) (incl. [samples](docs/samples.md), [C API / Python](docs/capi.md))
- One-key local loop: [`./onekey_start.sh`](onekey_start.sh)
- Samples: [`samples/`](samples/README.md) (per-module, on-demand)
- Media fixtures: [`samples/testdata/`](samples/testdata/README.md)
- Tests: [`tests/`](tests/README.md) (`unit/` + `integration/`)
- Bindings: [`bindings/`](bindings/README.md) (ctypes over `liboa_capi`)
- Dependency policy: [`research/comparisons/cpp_audio_libs_mit.md`](research/comparisons/cpp_audio_libs_mit.md)

## Modules

| Module | Role |
|--------|------|
| `core` | `AudioBuffer`, `Image`, `Status` |
| `dsp` | resample, STFT |
| `audiocodecs` | WAV read/write |
| `audioio` | cross-platform capture/playback |
| `features` | Mel, MFCC |
| `analysis` | energy VAD, speech segments, F0 (ACF) |
| `highgui` | `play` + waveform/Mel render + PPM |
| `dnn` | inference compat layer (ORT backend behind `-DWITH_ONNXRUNTIME`) |
| `asr` | whisper-tiny transcription via `oa::dnn` (real ONNX model) |
| `tts` / `generation` | task API stubs (await real models) |
| `capi` | C ABI (`#include <oa/capi/oa.h>`) for bindings |
| `opencv_bridge` | optional `cv::Mat` convert (`-DWITH_OPENCV=ON`) |

## License

MIT — see [LICENSE](LICENSE).
