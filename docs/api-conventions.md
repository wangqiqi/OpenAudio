# API conventions

The semantics behind the public `oa/**` headers, collected in one place.
Every public header is expected to agree with this page; deviations are
bugs. Versioning and packaging live in [capi.md](capi.md) and
[building.md](building.md).

## Errors

- C++ entry points fallible for reasons other than programming mistakes
  return `oa::Status` / `oa::StatusOr<T>`. No exceptions across the public
  API, no naked `bool` + out-param for fallible I/O.
- `Status::error` carries a `StatusCode` and a human message; messages are
  lowercase, prefixed with the function name (`"pitchF0: too short"`).
- The C API maps this to `oa_status` (`code` + `message[256]`); `code == 0`
  is success. Memory returned by C helpers is released with `oa_free` or a
  type-specific `*_free`, whichever the header documents.
- Programming mistakes (null handle where the header forbids one) may
  either return `OA_ERR_INVALID_ARG` or, for const-only inputs, be
  tolerated — whichever the header documents.
- One deliberate carve-out to the no-exceptions rule: contract violations
  that would otherwise produce a silently broken object —
  `AudioBuffer::resize` / `view` / `view_shared` / `adopt` with negative or
  out-of-range arguments (`adopt`: when `[offset, offset + num_samples)` does
  not fit the moved PCM vector), the `Image` constructor with an invalid
  size/channel count, and the three `opencv_bridge` converters
  (`image_to_mat` / `mat_to_image` / `mat_to_audio`) with an unusable
  input — throw `std::invalid_argument`. These are bugs in the caller's
  code, not environmental failures; library internals
  validate before constructing and translate to `Status` (IoError /
  InvalidArg), and the C ABI catches them in its `OA_CAPI_TRY` guards
  (mapped to an error `oa_status` with the message preserved).

## Units and scales

- **Audio**: `oa::AudioBuffer` is float32, interleaved channels, nominally
  in `[-1, 1]`. Buffer ops do not saturate unless documented
  (`oa::clip` exists for that).
- **Time**: seconds in results (`TimeSegment`, onsets); frame counts
  (samples per channel) in options. `hop_length` / `frame_length` /
  `n_fft` / `win_length` are always **samples**, never milliseconds.
- **Frequency**: Hz. **Level**: dBFS, 0 dB at full scale; dB differences
  (`top_db`, `level_threshold_db`) are relative.
- **Pitch**: F0 in Hz, shifts in semitones (12 = one octave).

## Sample-rate and channel propagation

- Every result that derives from an `AudioBuffer` carries the source
  format with it (`Spectrogram::source_format`, `PitchResult::sample_rate`,
  ...). Consumers never guess.
- Transforms that change the format say so and how: `resample` takes an
  explicit target rate and preserves channels; `mix_to_mono` says which
  downmix it uses (mean of channels).
- Channel order is the file order, interleaved (stereo: left first).
  `convert_channels` defines the paths it supports (2→1 mean, 1→2
  duplicate) and rejects undefined ones (2→3) rather than guessing.

## Framing and padding

- Frame count for windowed transforms: `1 + (n - win) / hop` when
  `center == false`, plus the half-window padding at both ends when
  `center == true` (the default). Zero padding beyond the signal edges.
- `win_length <= n_fft` pads the window symmetrically inside the FFT
  frame; `win_length == 0` means `n_fft`.
- Streaming transforms (`StftStream` / `IstftStream`) are **bit-identical
  to the batch transform** for the same framing — locked by tests, not
  by intention.

## Determinism and threads

- Default execution is serial and deterministic: `getNumThreads() == 1`.
- Parallel execution must reproduce serial output bit-for-bit; this is
  enforced by tests (`4-thread == serial`) rather than promised.
- `setNumThreads(n < 1)` clamps to 1. The C API mirrors both functions.

## Naming

- Files `snake_case`, types `PascalCase`, functions/methods `snake_case`
  (OpenCV-style C++ with `Status` instead of exceptions).
- C API: `oa_<object>_<action>` (`oa_audio_resample`, `oa_pitch_f0`),
  `oa_<thing>_options_default` fills defaults, `oa_<thing>_free` releases.
- Python bindings keep the C names minus the prefix
  (`read_wav`, `pitch_f0`, `time_stretch`).

## Header hygiene

- Headers under `modules/*/include/oa/**` never include third-party
  headers or leak third-party types. The sanctioned exception is
  `modules/opencv_bridge/include/oa/opencv_bridge/**` (OpenCV behind
  `WITH_OPENCV`); it is not part of the generated `oa/oa.hpp` umbrella.
- Headers stay header-light: heavy templates and implementation detail
  live in `src/`.

## ABI compatibility (C API)

- `OA_CAPI_ABI_VERSION` (header macro) == `oa_abi_version()` (runtime).
  Within one version the surface grows append-only: new functions, and
  new fields at the tail of options/result structs. See
  [capi.md](capi.md#abi-versioning).

## Versioning

- `project(OpenAudio VERSION ...)` in the root CMakeLists is the single
  version source; `oa/core/version.hpp` is generated from it and
  `oa_version()` / `oa::version()` report it.
- The CHANGELOG documents every visible change; ROADMAP files intent.

## Header index

> Coverage note: this table covers the 1.x-frozen surfaces; newer headers
> (`oa/core/log.hpp`, `oa/annotation/*`, `oa/gui/*`, `oa/tts`, `oa/generation`)
> are documented in their module docs (see [modules.md](modules.md)).

| Header | Contents |
|--------|----------|
| `oa/core/core.hpp` | umbrella for core: types, status, ops, parallel |
| `oa/core/types.hpp` | `AudioBuffer`, `Spectrogram`, `Image`, `AudioFormat` |
| `oa/core/ops.hpp` | buffer arithmetic and channel transforms |
| `oa/core/parallel.hpp` | `parallel_for`, `setNumThreads` |
| `oa/core/status.hpp` | `Status`, `StatusOr`, `StatusCode` |
| `oa/dsp/stft.hpp` | STFT / istft, complex forms, per-channel, streaming, Griffin-Lim |
| `oa/dsp/resample.hpp` | anti-aliased polyphase sinc resampler |
| `oa/dsp/filters.hpp` | RBJ biquads, `apply_fir`, `fft_convolve` |
| `oa/dsp/time_stretch.hpp` | WSOLA `time_stretch`, `pitch_shift` |
| `oa/dsp/acf.hpp` | FFT-based autocorrelation |
| `oa/dsp/mono.hpp` | mono downmix |
| `oa/dsp/window.hpp` | window functions |
| `oa/features/mel.hpp` | mel spectrogram, sparse filterbank |
| `oa/features/mfcc.hpp` | MFCC |
| `oa/features/spectral.hpp` | descriptors, delta, fbank, dB, CMVN |
| `oa/analysis/analysis.hpp` | VAD (energy + spectral + neural), segments, SNR, onsets, pitch |
| `oa/audiocodecs/io.hpp` | multi-format read/write: WAV (16/24-bit PCM, 32-bit float), MP3, OGG Vorbis; FLAC/Opus via `WITH_*` |
| `oa/audioio/audioio.hpp` | device playback / capture |
| `oa/highgui/highgui.hpp` | render + `imwrite` (PPM/PNG), play |
| `oa/capi/*.h` | the stable C ABI (see capi.md) |
| `oa/dnn/dnn.hpp` | inference compat layer (Session/Tensor/backends) |
| `oa/dnn/bundle.hpp` | bundle MANIFEST + license admission policy |
| `oa/asr/asr.hpp` | ASR: `transcribe` + `Recognizer` (whisper-tiny / sherpa zipformer bundles via `oa::dnn`, MANIFEST-routed) + `StreamingRecognizer` (chunked incremental decoding) |
| `oa/tts/tts.hpp` | TTS: `synthesizePhonemeIds` + `synthesize(text)` (piper voice bundles via `oa::dnn`; text rides the bundle lexicon + G2P-lite, OOV is an explicit error) |
| `oa/opencv_bridge/opencv_bridge.hpp` | optional `cv::Mat` interop |
