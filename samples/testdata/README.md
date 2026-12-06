# Sample / test media

Small, redistributable fixtures for **samples** and **tests** (kept under `samples/testdata/`).

All audio here is **CC0 / public domain** or **generated in-tree**.

## Layout

| Path | Content | License |
|------|---------|---------|
| `speech/` | Synthetic English speech + transcript (16 kHz mono PCM) | CC0 |
| `formats/` | Tiny WAV / MP3 / OGG for demux smoke tests | CC0 |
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

### music/goldberg_aria_10s.wav

- Kimiko Ishizaka — *Open Goldberg Variations*, Aria (CC0)  
  https://archive.org/details/OpenGoldbergVariations
- 10-second PCM excerpt for local testing.

### synthetic/

Generated for OpenAudio; treat as public domain / CC0.
