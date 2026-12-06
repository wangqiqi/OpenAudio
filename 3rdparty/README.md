# Third-party dependencies

Vendored libraries must be public domain, MIT, or MIT-0.

Planned / optional:

- **miniaudio** — `audiocodecs` / `audioio` (MP3/FLAC decode, device I/O)
- **muFFT** — faster FFT in `dsp`
- **r8brain-free-src** — high-quality resample
- **stb** — PNG write in `highgui`

v0.1 ships with in-tree WAV I/O and a built-in DFT so the default build has **zero** mandatory third-party downloads.
