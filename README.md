# OpenAudio

MIT-licensed, OpenCV-style C++17 library for speech: codecs, DSP, features, and (later) ASR/TTS/generation.

## Quick start

```bash
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/samples/read_mel /path/to/audio.wav
```

Desktop demo (stubs until audioio/highgui are fully implemented):

```bash
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,audioio,highgui
```

## Modules

| Module | Role |
|--------|------|
| `core` | `AudioBuffer`, `Image`, `Status` |
| `dsp` | resample, STFT |
| `audiocodecs` | file read/write (WAV; MP3/FLAC when miniaudio is vendored) |
| `audioio` | device capture/playback (optional) |
| `features` | Mel, MFCC |
| `highgui` | play + feature visualization (optional) |
| `analysis` / `dnn` / `asr` / `tts` / `generation` | stubs |

See [research/comparisons/cpp_audio_libs_mit.md](research/comparisons/cpp_audio_libs_mit.md) for MIT dependency policy.

## License

MIT — see [LICENSE](LICENSE).
