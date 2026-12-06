# OpenAudio

MIT-licensed, OpenCV-style C++17 library for speech: codecs, DSP, features, playback, and (later) ASR/TTS/generation.

**In-tree first:** WAV codecs, DSP/features, and Linux device I/O are implemented in this repo.
No vendored miniaudio. Linux playback/capture uses ALSA through `dlopen("libasound.so.2")`
(runtime `libasound2`, no build-time amalgamation).

## Quick start

```bash
# Algorithms
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features
cmake --build build -j
./build/samples/read_mel testdata/speech/sample-speech-short.wav

# Desktop: playback + Mel visualization (needs libasound.so.2 at runtime)
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,audioio,highgui
cmake --build build -j
./build/samples/play_mel testdata/synthetic/tone_440_16k_mono.wav
```

Bundled fixtures: [`testdata/`](testdata/README.md).

## Dependency policy

Implement what we can. Third-party only when necessary (notably **DNN runtimes**).
Public headers never expose third-party types.

Details: [research/comparisons/cpp_audio_libs_mit.md](research/comparisons/cpp_audio_libs_mit.md).

## Modules

| Module | Role |
|--------|------|
| `core` | `AudioBuffer`, `Image`, `Status` |
| `dsp` | resample, STFT (in-tree) |
| `audiocodecs` | WAV read/write (in-tree) |
| `audioio` | Linux ALSA playback/capture (in-tree + system libasound) |
| `features` | Mel, MFCC (in-tree) |
| `highgui` | `play` + waveform/Mel render + PPM `imwrite` |
| `dnn` | inference compat layer (ORT optional) |
| `analysis` / `asr` / `tts` / `generation` | analysis + task APIs (stubs / thin) |

## License

MIT — see [LICENSE](LICENSE).
