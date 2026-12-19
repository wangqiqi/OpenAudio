# Samples

Examples are organized **by module**, similar to OpenCV’s example groups, and are built
**on demand**.

## Layout

```text
samples/
  common/           shared helpers
  core/
  dsp/
  audiocodecs/
  features/
  analysis/
  audioio/
  highgui/
  dnn/
  asr/              # whisper-tiny transcription demo (group `asr`)
  capi/             # C API consumers: hello_c, hello_dsp
  player/           # oa::gui demo (group `gui`): waveform + annotations + transport
  annotator/        # oa::annotation demo (group `gui`): VAD/ASR pre-label → editor → export
```

## Select what to build

| Option | Meaning |
|--------|---------|
| `BUILD_OA_SAMPLES=ON/OFF` | Master switch |
| `OPENAUDIO_SAMPLES_LIST=all` | Default: every sample whose modules are enabled |
| `OPENAUDIO_SAMPLES_LIST=features,analysis` | Only those groups |
| `BUILD_oa_sample_<name>=OFF` | Disable one binary |

Samples also require the corresponding library modules (`BUILD_oa_*` / `OPENAUDIO_BUILD_LIST`).

```bash
cmake -S . -B build \
  -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,analysis,audioio,highgui,dnn \
  -DOPENAUDIO_SAMPLES_LIST=all
cmake --build build -j

./build/samples/features/read_mel samples/testdata/speech/sample-speech-short.wav
```

With the Makefile generator, binaries are typically under `build/samples/<group>/`.

Media fixtures live in [`../samples/testdata/`](../samples/testdata/README.md) (shared with `tests/` via `OA_TESTDATA_DIR`).
