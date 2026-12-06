# OpenAudio

MIT-licensed, OpenCV-style C++17 library for speech: codecs, DSP, features, analysis, playback, and (later) ASR/TTS/generation.

**In-tree first, cross-platform audio I/O** — no vendored miniaudio.

| OS | `audioio` backend |
|----|-------------------|
| Linux | ALSA via `dlopen("libasound.so.2")` |
| Windows | WASAPI (shared mode) |
| macOS | CoreAudio `AudioQueue` |

File codecs: in-tree **WAV** only for now.

## Quick start

```bash
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,analysis
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/samples/analyze_speech testdata/speech/sample-speech-short.wav
```

Desktop playback:

```bash
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,audioio,highgui,analysis
cmake --build build -j
./build/samples/play_mel testdata/synthetic/tone_440_16k_mono.wav
```

## Docs & tests

- Documentation: [`docs/`](docs/README.md)
- Integration tests: [`tests/`](tests/README.md) (unit tests stay in `modules/*/test/`)
- Fixtures: [`testdata/`](testdata/README.md)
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
| `dnn` | inference compat layer |
| `asr` / `tts` / `generation` | task API stubs |

## License

MIT — see [LICENSE](LICENSE).
