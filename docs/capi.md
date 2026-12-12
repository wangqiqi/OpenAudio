# C API & Python bindings

## C API

```c
#include <oa/capi/oa.h>
```

Link `oa_capi` (`OpenAudio::capi`). Default build produces a **shared** library when
`OPENAUDIO_CAPI_SHARED=ON` (default) so language bindings can `dlopen` it.

| Header | Surface |
|--------|---------|
| `oa_status.h` | `oa_status`, `oa_version`, `oa_free`, `oa_set_num_threads` / `oa_get_num_threads`, `oa_abi_version` |
| `oa_audio.h` | opaque `oa_audio` buffer (`oa_audio_create`, `oa_audio_clone`, data access), `oa_audio_resample` |
| `oa_codecs.h` | `oa_read_wav` / `oa_write_wav` / `oa_write_wav_bits` (16/24/32) |
| `oa_dsp.h` | `oa_stft` / `oa_stft_complex` / `oa_istft`, `oa_stft_stream` / `oa_istft_stream` handles; biquad designs + `oa_apply_biquad` / `oa_apply_fir` / `oa_fft_convolve`; per-channel `oa_stft_channels` / `oa_istft_channels`; `oa_griffin_lim`; `oa_time_stretch` / `oa_pitch_shift` |
| `oa_features.h` | `oa_mel_spectrogram` (full option set), `oa_mfcc`, spectral descriptors, `oa_delta`, `oa_fbank_from_spectrogram`, `oa_power_to_db` / `oa_db_to_power`, `oa_cmvn` |
| `oa_analysis.h` | `oa_vad_energy` / `oa_speech_segments` / `oa_pitch_f0`; `oa_vad_spectral` + `oa_speech_segments_spectral`, `oa_estimate_snr`, `oa_nonsilent_segments`, `oa_detect_onsets` |
| `oa_ops.h` | buffer ops (`oa_ops_add` / `mix_weighted` / `concat` / `reverse` / `pad` / `clip` / `normalize_*` / `quantize` / `convert_channels` / `swap_stereo`) |

Sample:

```bash
./build/samples/capi/hello_c samples/testdata/speech/sample-speech-short.wav
```

## Python (ctypes)

Stdlib only — no pybind11 / cffi.

```bash
cmake -S . -B build -DOPENAUDIO_CAPI_SHARED=ON \
  -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,analysis,capi
cmake --build build -j

export OA_CAPI_LIB="$(find build -name 'liboa_capi.so' | head -1)"
python3 bindings/python/examples/smoke_wav_mel.py
```

```python
from openaudio import read_wav, mel_spectrogram, resample, pitch_f0, version
audio = read_wav("samples/testdata/speech/sample-speech-short.wav")
mel = mel_spectrogram(audio)
down = resample(audio, 8000)
pitch = pitch_f0(audio, fmax=500.0)
pcm = audio.data()          # zero-copy float32 memoryview over the C buffer
```

Override library path with `OA_CAPI_LIB` if auto-discovery fails.

## ABI versioning

The C headers carry `OA_CAPI_ABI_VERSION` (currently **1**) and the runtime
query `oa_abi_version()`; Python mirrors both as `openaudio.OA_CAPI_ABI_VERSION`
and `openaudio.abi_version()`. The contract within one version:

- The surface only grows **append-only** — new functions, and new fields at
  the **tail** of options/result structs. Existing fields keep their order
  and type; existing functions keep their signatures.
- Anything else is a breaking change and bumps the version.
- Bindings compiled against a newer header should call `oa_abi_version()`
  before using anything newer than the loaded library provides
  (`OA_CAPI_ABI_AT_LEAST(n)` helps at compile time).

## OpenCV

Unrelated to C API. Optional C++ bridge: `-DWITH_OPENCV=ON` (see [architecture.md](architecture.md)).
