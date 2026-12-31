# OpenAudio

MIT-licensed, OpenCV-style C++17 library for speech: codecs, DSP, features, analysis, playback, headless GUI widgets, ASR, and TTS (generation in exploration).

**In-tree first, cross-platform audio I/O** — no vendored miniaudio.

| OS | `audioio` backend |
|----|-------------------|
| Linux | ALSA via `dlopen("libasound.so.2")` |
| Windows | WASAPI (shared mode) |
| macOS | CoreAudio `AudioQueue` |

File codecs: WAV/MP3/OGG Vorbis in the default build; FLAC/Opus behind
`WITH_FLAC`/`WITH_OPUS`.

**Status**: v1.11.0 (2026-12) — the 1.x API freeze is cut; v1.10.x closed
the post-review patch train (health check, AIFF reader, CI hardening), and
v1.11.0 lands `ChunkedReader` streaming decode plus the SPRINT-013
review-fix train: FLAC/OGG decode hardening (type-confusion, stereo,
near-cap guards) and the decode-cap work; see the
[changelog](CHANGELOG.md) and [roadmap](ROADMAP.md).

## Gallery

Every image below is rendered **by OpenAudio itself** — `highgui::renderSpectrogram` /
`renderMel` / `renderWaveform`, written through the in-tree PNG writer
(`./build/samples/highgui/render_gallery docs/images`):

| Music — Goldberg aria (dB spectrogram) | Linear chirp (dB spectrogram) |
| :------------------------------------: | :---------------------------: |
| ![](docs/images/oa_spectrogram_music.png) | ![](docs/images/oa_spectrogram_chirp.png) |
| **Speech — log-mel** | **Speech — waveform** |
| ![](docs/images/oa_mel_speech.png) | ![](docs/images/oa_waveform_speech.png) |

And the first real `oa::gui` application — waveform, annotations and transport,
rendered **headless** by the [`player`](samples/player/audio_player.cpp) sample
on a `RasterSurface` (PPM output, then converted to PNG):

![](docs/images/oa_player_gui.png)

And the sounds behind the images (CC0 fixtures, playable on GitHub):

**[speech](samples/testdata/speech/sample-speech-short.wav)** · **[music — Goldberg aria](samples/testdata/music/goldberg_aria_10s.wav)** · **[chirp](samples/testdata/synthetic/chirp_16k_mono.wav)**

## Quick start

Requires CMake ≥ 3.16 and a C++17 compiler. The default build has **no
third-party dependencies** (optional `WITH_ONNXRUNTIME` / `WITH_OPENCV` are
opt-in; see [3rdparty/README.md](3rdparty/README.md) for the vendor policy).

```bash
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,analysis
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/samples/analysis/analyze_speech samples/testdata/speech/sample-speech-short.wav
```

Desktop playback (same `build/`):

```bash
cmake -S . -B build \
  -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,audioio,highgui,analysis,gui \
  -DOPENAUDIO_SAMPLES_LIST=all
cmake --build build -j
./build/samples/highgui/play_mel samples/testdata/synthetic/tone_440_16k_mono.wav
# GUI player: waveform + annotations + transport (soft-skips audio without a device)
./build/samples/player/player samples/testdata/speech/sample-speech-short.wav
```

Only build some example groups:

```bash
cmake -S . -B build -DOPENAUDIO_SAMPLES_LIST=features,analysis
```

## Docs & tests

- Roadmap: [`ROADMAP.md`](ROADMAP.md) · Changelog: [`CHANGELOG.md`](CHANGELOG.md)
- Documentation: [`docs/`](docs/README.md) (incl. [samples](docs/samples.md), [C API / Python](docs/capi.md))
- GUI design: [`docs/gui.md`](docs/gui.md) (widgets, `App` runtime, annotation format, GuiLite credit)
- One-key local loop: [`./onekey_start.sh`](onekey_start.sh)
- Samples: [`samples/`](samples/README.md) (per-module, on-demand)
- Media fixtures: [`samples/testdata/`](samples/testdata/README.md)
- Tests: [`tests/`](tests/README.md) (`unit/` + `integration/`)
- Bindings: [`bindings/`](bindings/README.md) (ctypes over `liboa_capi`)
- Downstream example: [`examples/consumer/`](examples/consumer/README.md) (FetchContent / `find_package`)
- Dependency / vendor policy: [`3rdparty/README.md`](3rdparty/README.md)

## Modules

### Module graph

Dependencies point downward; every module ultimately rests on `core`.
The graph shows the complete set of direct dependencies from
`OA_DEPS_*` in
[cmake/OpenAudioOptions.cmake](cmake/OpenAudioOptions.cmake) — the
authoritative list, kept honest by construction (no cycles, verified);
`internal/` headers are PRIVATE and draw no edges.

```mermaid
graph TD
    subgraph api["Task & interface"]
        asr["asr"]
        tts["tts"]
        generation["generation (stub)"]
        capi["capi"]
    end
    subgraph app["Analysis & display"]
        analysis["analysis"]
        gui["gui"]
        highgui["highgui"]
    end
    subgraph cap["Capability & algorithms"]
        dnn["dnn (compat layer)"]
        features["features"]
        dsp["dsp"]
        audiocodecs["audiocodecs"]
        audioio["audioio"]
        annotation["annotation"]
    end
    core["core"]

    asr --> analysis
    asr --> dnn
    asr --> dsp
    tts --> dnn
    capi --> analysis
    capi --> features
    capi --> audiocodecs
    capi --> dsp
    analysis --> dnn
    analysis --> features
    analysis --> dsp
    gui --> annotation
    highgui --> audioio
    highgui --> features
    highgui --> dsp
    features --> dsp
    dsp --> core
    dnn --> core
    features --> core
    audiocodecs --> core
    audioio --> core
    annotation --> core
    asr --> core
    tts --> core
    generation --> core
    capi --> core
    gui --> core
    highgui --> core
    analysis --> core
```

`opencv_bridge` (`-DWITH_OPENCV=ON`) depends on `core` only and is not part
of the default build.

### Module roles

| Module | Role |
|--------|------|
| `core` | `AudioBuffer`, `Image`, `Status` |
| `dsp` | resample, STFT |
| `audiocodecs` | multi-format read (WAV/MP3/OGG; FLAC/Opus via `WITH_FLAC`/`WITH_OPUS`) + WAV write |
| `audioio` | cross-platform capture/playback |
| `features` | Mel, MFCC |
| `analysis` | energy + neural VAD (silero-vad), speech segments, F0 (ACF) |
| `highgui` | `play` + waveform/Mel render + PPM/PNG |
| `gui` | headless-first widgets + `App` runtime (waveform, annotations, transport) |
| `annotation` | speech annotation model + JSON/TextGrid/RTTM/CTM I/O |
| `dnn` | inference compat layer (ORT backend behind `-DWITH_ONNXRUNTIME`); bundle MANIFEST + license admission |
| `asr` | whisper-tiny transcription with word/segment timestamps via `oa::dnn` |
| `tts` / `generation` | `tts` synthesizes MANIFEST-bundled piper voices (`piper-vits-1`, in-tree G2P-lite); `generation` remains a task-API stub |
| `capi` | C ABI (`#include <oa/capi/oa.h>`) for bindings |
| `opencv_bridge` | optional `cv::Mat` convert (`-DWITH_OPENCV=ON`) |

## Acknowledgments

- **[GuiLite](https://github.com/68244788/GuiLite)** (Apache-2.0) — source of the
  design ideas `oa::gui` absorbs: a posted-message event loop, a widget tree
  with virtual paint / hit-test, and a surface abstraction decoupling painting
  from window systems. **No GuiLite code is copied** — see
  [docs/gui.md](docs/gui.md#relation-to-guilite) for the full license analysis.
- **OpenCV** — the engineering model: in-tree modules with honest dependency
  graphs, generated umbrellas, and primitives testable without a display.
- **CC0 fixture authors** — the sample media under
  [`samples/testdata/`](samples/testdata/README.md) that make the gallery
  playable.

## License

MIT — see [LICENSE](LICENSE).
