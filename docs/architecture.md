# Architecture

OpenAudio mirrors OpenCV’s **modules + BUILD_LIST** idea for speech.

## Layers

```text
core                     AudioBuffer, Image, Status
  ├─ audiocodecs         file I/O (WAV/MP3/OGG; FLAC/Opus via WITH_*)
  ├─ audioio             device I/O (ALSA via dlopen, WASAPI, CoreAudio)
  ├─ dsp                 resample, STFT, filters, time-stretch
  ├─ dnn                 inference compat layer (optional ORT backend)
  │    ├─ analysis       VAD (energy/spectral/neural), F0, segments, onsets
  │    ├─ features       Mel, MFCC, descriptors
  │    ├─ asr            whisper pipeline + word/segment timestamps
  │    └─ tts            piper voice synthesis (piper-vits-1 + G2P-lite); generation stub
  ├─ highgui             play + waveform/Mel images
  ├─ annotation          annotation model + JSON/TextGrid/RTTM/CTM
  ├─ gui                 message-driven widgets + App runtime
  └─ capi                C ABI (opaque handles) → bindings/
```

(Each line reads "module — depends on `core` plus the parents shown"; the
authoritative per-module list lives in `AGENTS.md` and
`cmake/OpenAudioOptions.cmake`.)

## Data model

- `AudioBuffer`: float32 interleaved PCM ≈ `[-1, 1]`
- `Spectrogram`: row-major `[n_frames, n_bins]`
- `Status` / `StatusOr<T>`: primary error channel (no exceptions for control flow)

## Dependency policy

1. **In-tree first** — WAV, DSP, features, analysis, OS audio backends.
2. **No fat amalgamation** in the default tree (miniaudio was removed).
3. **DNN runtimes** (ONNX Runtime, …) are the main justified third-party class; hide behind `oa::dnn`.
4. Public headers never expose third-party types.

Details: maintainer-local `.growing/research/comparisons/` (not part of this repository).

## Repository layout

```text
modules/<name>/     OpenCV-style module (include/, src/)
tests/unit/         Per-module unit tests
tests/integration/  Cross-module pipelines
docs/               User & design docs
samples/<module>/   On-demand examples (OPENAUDIO_SAMPLES_LIST)
samples/testdata/   Shared media fixtures (samples + tests)
3rdparty/           Optional vendors: vendored single-file PD/MIT-0 codecs
                    (dr_mp3/stb_vorbis) + WITH_* externals; see 3rdparty/README.md
cmake/              Module macros & options
bindings/           Language bindings (consume capi only)
```

## C API

Thin `extern "C"` facade in `modules/capi/`:

- Headers: `#include <oa/capi/oa.h>`
- Headers: `oa.h`, `oa_status.h`, `oa_audio.h`, `oa_codecs.h`, `oa_dsp.h`,
  `oa_features.h`, `oa_analysis.h`, `oa_ops.h` (no C++ in public `.h`)
- Covers: version, buffer ops, WAV read/write, resample, mel/MFCC, analysis
  (VAD/F0/SNR), buffer op family

## OpenCV bridge (optional)

Core type is **`AudioBuffer`**, not `cv::Mat`. For vision interop only:

```bash
cmake -S . -B build -DWITH_OPENCV=ON \
  -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,capi,opencv_bridge
```

```cpp
#include <oa/opencv_bridge/opencv_bridge.hpp>
cv::Mat m = oa::opencv_bridge::spectrogram_to_mat(spec);
cv::Mat a = oa::opencv_bridge::audio_to_mat(buf);
oa::Image img = oa::opencv_bridge::mat_to_image(m);
```

Not included from `oa/oa.hpp`.

