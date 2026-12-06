# Samples

OpenCV-style examples, **grouped by module**. Only groups listed in
`OPENAUDIO_SAMPLES_LIST` (and whose modules are enabled) are built.

```bash
# Build all samples for currently enabled modules
cmake -S . -B build -DBUILD_OA_SAMPLES=ON -DOPENAUDIO_SAMPLES_LIST=all

# Only features + analysis demos
cmake -S . -B build -DOPENAUDIO_SAMPLES_LIST=features,analysis

# Disable one sample
cmake -S . -B build -DBUILD_oa_sample_play_mel=OFF
```

Binaries land in `build/samples/<group>/` (or flat under `build/samples/` depending on generator) with names like `buffer_basics`, `read_mel`, …

| Group | Samples |
|-------|---------|
| `core` | `buffer_basics` |
| `dsp` | `resample_stft` |
| `audiocodecs` | `wav_roundtrip` |
| `features` | `read_mel`, `mfcc_print` |
| `analysis` | `analyze_speech` |
| `audioio` | `play_tone` |
| `highgui` | `play_mel` |
| `dnn` | `session_stub` |
| `capi` | `hello_c` |

Media: [`testdata/`](testdata/README.md) (also used by `tests/` through `OA_TESTDATA_DIR`).
