# OpenAudio

MIT-licensed, OpenCV-style C++17 library for speech: codecs, DSP, features, playback, and (later) ASR/TTS/generation.

## Quick start

```bash
# Algorithms only (no device I/O)
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features
cmake --build build -j
./build/samples/read_mel testdata/speech/sample-speech-short.wav

# Desktop: playback + Mel visualization
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,audioio,highgui
cmake --build build -j
./build/samples/play_mel testdata/synthetic/tone_440_16k_mono.wav
```

Bundled fixtures: [`testdata/`](testdata/README.md).

`WITH_MINIAUDIO` defaults ON (vendored under `3rdparty/miniaudio`) for device I/O and MP3/OGG/FLAC decode. Disable with `-DWITH_MINIAUDIO=OFF` for a pure in-tree WAV build.

## Dependency policy

**Implement in-tree first.** Third-party only when necessary. Public headers never expose third-party types.

`modules/dnn` is a **compatibility layer** (`Session` / `Tensor` / backends). ASR/TTS talk only to `oa::dnn`.

Details: [research/comparisons/cpp_audio_libs_mit.md](research/comparisons/cpp_audio_libs_mit.md).

## Modules

| Module | Role |
|--------|------|
| `core` | `AudioBuffer`, `Image`, `Status` |
| `dsp` | resample, STFT (in-tree) |
| `audiocodecs` | WAV in-tree; MP3/OGG/FLAC via miniaudio |
| `audioio` | device capture/playback (miniaudio) |
| `features` | Mel, MFCC (in-tree) |
| `highgui` | `play` + waveform/Mel render + PPM `imwrite` |
| `dnn` | inference compat layer (ORT optional) |
| `analysis` / `asr` / `tts` / `generation` | analysis + task APIs (stubs / thin) |

## License

MIT — see [LICENSE](LICENSE). miniaudio is public domain / MIT-0 (see `3rdparty/miniaudio/LICENSE`).
