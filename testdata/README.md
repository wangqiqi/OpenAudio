# OpenAudio testdata

Small, redistributable fixtures for unit tests and samples — same role as OpenCV’s `opencv_extra` media, kept tiny for CI.

All audio here is **CC0 / public domain** or **generated in-tree** (no GPL, no “research only”).

## Layout

| Path | Content | License |
|------|---------|---------|
| `speech/` | Synthetic English speech + transcript (16 kHz mono PCM) | CC0 (SampleFiles / eSpeak NG) |
| `formats/` | Tiny WAV / MP3 / OGG tone samples for demux smoke tests | CC0 (SampleFiles) |
| `music/` | 10 s stereo cut of Bach *Goldberg* Aria | CC0 (Open Goldberg Variations) |
| `synthetic/` | Tone / chirp / silence generated for this repo | Public domain (OpenAudio) |

Checksums: [`SHA256SUMS`](SHA256SUMS).

## Quick use

```bash
./build/samples/read_mel testdata/speech/sample-speech-short.wav
./build/samples/read_mel testdata/synthetic/tone_440_16k_mono.wav
```

## Attribution

### speech/ + formats/

- Source: [SampleFiles](https://www.samplefiles.online/) (speech: [transcription samples](https://www.samplefiles.online/sample-audio-for-transcription))
- License: **CC0 1.0 Universal**
- Speech was synthesized with eSpeak NG (formant); no human recordings.
- Transcript for speech files is in `speech/sample-speech-transcript.txt`.

### music/goldberg_aria_10s.wav

- Source recording: Kimiko Ishizaka — *Open Goldberg Variations*, BWV 988, Aria  
  https://archive.org/details/OpenGoldbergVariations
- License: **CC0 1.0 Universal**
- This file is a **10-second PCM excerpt** (44.1 kHz stereo) derived from the Archive.org Ogg for local testing. Credit appreciated, not required.

### synthetic/

Generated with ffmpeg / Python for OpenAudio; no third-party content. Treat as public domain / CC0.
