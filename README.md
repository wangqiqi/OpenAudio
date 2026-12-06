# OpenAudio

MIT-licensed, OpenCV-style C++17 library for speech: codecs, DSP, features, and (later) ASR/TTS/generation.

## Quick start

```bash
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/samples/read_mel testdata/speech/sample-speech-short.wav
```

Bundled fixtures (CC0 / public domain): [`testdata/`](testdata/README.md).
```

Desktop demo (stubs until audioio/highgui are fully implemented):

```bash
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,audioio,highgui
```

## Dependency policy

**Implement in-tree first.** Third-party only when necessary (codecs beyond WAV, device I/O helpers, and especially **DNN runtimes**). Public headers never expose third-party types.

`modules/dnn` is a **compatibility layer** (`Session` / `Tensor` / backends). ASR/TTS talk only to `oa::dnn`; ONNX Runtime is an optional private backend (`WITH_ONNXRUNTIME`), not a direct dependency of task code.

Details: [research/comparisons/cpp_audio_libs_mit.md](research/comparisons/cpp_audio_libs_mit.md).

## Modules

| Module | Role |
|--------|------|
| `core` | `AudioBuffer`, `Image`, `Status` |
| `dsp` | resample, STFT (in-tree) |
| `audiocodecs` | file read/write (in-tree WAV) |
| `audioio` | device capture/playback (optional) |
| `features` | Mel, MFCC (in-tree) |
| `highgui` | play + feature visualization (optional) |
| `dnn` | inference compat layer (ORT optional) |
| `analysis` / `asr` / `tts` / `generation` | analysis + task APIs (stubs / thin) |

## License

MIT — see [LICENSE](LICENSE).
