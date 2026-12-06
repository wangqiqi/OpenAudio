# Changelog

All notable changes to OpenAudio are documented in this file.

## [Unreleased]

## [0.5.6] - 2026-12-06

### Changed

- **core**: document `AudioBuffer::view` as a deep-copied slice (matches implementation).
- **repo**: tidy `.gitignore` (build / artifacts / IDE / secrets).

### Fixed

- **audioio**: `AudioPlayer` / `AudioCapture` move-assign now releases the previous device before taking ownership.
- **audioio**: `play(..., block=false)` runs on a detached thread that owns the player through drain (no longer ignores `block`).
- **audioio/ALSA**: bound write recover/`prepare` retries; return errors on zero-frame writes instead of silent OK.
- **audioio/WASAPI**: `CoUninitialize` only when this thread owned an `S_OK` COM init; capture keeps unread packet samples in a pending buffer.
- **audioio/CoreAudio**: capture AudioQueue callback uses non-blocking ring `try_write` (no wait on realtime thread).
- **features**: `melFromSpectrogram` rejects spectrograms whose `n_bins` does not match `n_fft/2+1`.

## [0.5.5] - 2026-12-06

### Changed

- Single version source: generate `oa/core/version.hpp` from CMake `project(... VERSION ...)`.
- Highgui sample writes PPM artifacts beside the executable (not the repo root).

## [0.5.4] - 2026-12-06

### Changed

- Move media fixtures to `samples/testdata/` shared by samples and tests (`OA_TESTDATA_DIR`).
