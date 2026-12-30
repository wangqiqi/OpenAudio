# Sample / test media

Small, redistributable fixtures for **samples** and **tests** (kept under `samples/testdata/`).

All audio here is **CC0 / public domain** or **generated in-tree**.

## Layout

| Path | Content | License |
|------|---------|---------|
| `speech/` | Synthetic English speech + transcript (16 kHz mono PCM) | CC0 |
| `formats/` | Tiny WAV / MP3 / OGG for demux smoke tests + generated MP3/OGG/FLAC/Opus decode tones + generated AIFF/AIFF-C tones + guard-rejection fixtures (SPRINT-010) | CC0 / PD |
| `music/` | 10 s stereo cut of Bach *Goldberg* Aria | CC0 |
| `synthetic/` | Tone / chirp / silence | Public domain (OpenAudio) |

Checksums: [`SHA256SUMS`](SHA256SUMS).

## Quick use

```bash
./build/samples/features/read_mel samples/testdata/speech/sample-speech-short.wav
./build/samples/features/read_mel samples/testdata/synthetic/tone_440_16k_mono.wav
```

CMake defines `OA_TESTDATA_DIR` to this directory for tests and sample binaries.

## Attribution

### speech/ + formats/

- Source: [SampleFiles](https://www.samplefiles.online/)
- License: **CC0 1.0 Universal**
- Speech synthesized with eSpeak NG; transcript in `speech/sample-speech-transcript.txt`.

### formats/tone_440_44100_mono.mp3 / .ogg / .opus, tone_stereo_44100.ogg, tone_440_16k_mono.flac

Generated for OpenAudio with ffmpeg (`sine` lavfi source; the stereo OGG
joins a 440 Hz and a 660 Hz sine into L/R — two distinct frequencies so the
interleaved channel layout is observable; MP3 at 96 kbps, OGG via libvorbis
-q:a 4, Opus via libopus -b:a 96k, FLAC via the lossless `flac` encoder) as
audible decode fixtures; public domain / CC0. The ffmpeg
CLI is a local dev tool only — never part of the build or the repository
toolchain.

### formats/tone_440_16k_mono_8 / _16 / _24.aiff, aiffc_fl32.aiff

Generated in-tree by `tests/unit/gen_aiff_fixtures.py` (hand-rolled
big-endian AIFF/AIFF-C writer — Python's `aifc` module is gone in 3.12):
440 Hz sine, 16 kHz mono, 100 ms. The three `.aiff` files are decode
fixtures (8/16/24-bit PCM); `aiffc_fl32.aiff` is a *rejection* fixture
(AIFF-C `fl32`) that the reader must refuse with `NotImplemented`.
Public domain / CC0.

### music/goldberg_aria_10s.wav

- Kimiko Ishizaka — *Open Goldberg Variations*, Aria (CC0)  
  https://archive.org/details/OpenGoldbergVariations
- 10-second PCM excerpt for local testing.

### synthetic/

Generated for OpenAudio; treat as public domain / CC0.
