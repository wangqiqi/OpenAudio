# Bindings

Language bindings target the **C API** (`#include <oa/capi/oa.h>`, link / load `liboa_capi`).

## Build shared `liboa_capi`

```bash
cmake -S . -B build -DOPENAUDIO_CAPI_SHARED=ON \
  -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,analysis,capi
cmake --build build -j
# → build/modules/capi/liboa_capi.so (Ninja/Make path may vary; use find)
```

`OPENAUDIO_CAPI_SHARED` defaults to **ON**. Set `-DOPENAUDIO_CAPI_SHARED=OFF` for a static-only tree.

## Python (ctypes)

| Path | Role |
|------|------|
| `bindings/python/openaudio/` | Package — the full C API surface: WAV read/write, audio creation, resample, buffer ops (`add` / `clip` / `normalize_*` / …), `mel_spectrogram`, `stft` / `stft_complex` / `istft`, the `StftStream` / `IstftStream` handles, VAD + `speech_segments`, `pitch_f0` |
| `bindings/python/examples/smoke_wav_mel.py` | Smoke with value assertions against `samples/testdata/` |

```bash
OA_CAPI_LIB=$(find build -name 'liboa_capi.so' | head -1) \
  python3 bindings/python/examples/smoke_wav_mel.py
```

No third-party Python packages required.

## Next (not in tree yet)

- PyPI wheel / `cbindgen` Rust / cgo Go
- Full audioio play surface on C API
