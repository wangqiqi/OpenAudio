# OpenAudio documentation

| Doc | Contents |
|-----|----------|
| [building.md](building.md) | Configure, build, options, platforms |
| [architecture.md](architecture.md) | Module layout, data model, dependency policy |
| [modules.md](modules.md) | Per-module API overview |
| [testing.md](testing.md) | Unit vs integration tests, fixtures |
| [samples.md](samples.md) | Per-module examples and `OPENAUDIO_SAMPLES_LIST` |
| [capi.md](capi.md) | C API + Python ctypes bindings |
| [api-conventions.md](api-conventions.md) | frozen 1.x semantics: errors, units, framing, determinism |
| [gui.md](gui.md) | `oa::gui`: message-driven widgets, `App` runtime, annotation format, GuiLite credit |
| [annotation.md](annotation.md) | `oa::annotation`: speech annotation model, JSON/TextGrid/RTTM/CTM, editor, `annotator` sample |

Design notes live under [`../research/`](../research/) — the decision
records behind shipped features:

| Decision record | Feature |
|-----------------|---------|
| [in-tree-dsp.md](../research/decisions/in-tree-dsp.md) | owning the DSP stack in-tree (no vendored FFT/dsp) |
| [multichannel-stft.md](../research/decisions/multichannel-stft.md) | per-channel `stft_channels` / `istft_channels` |
| [time-stretch.md](../research/decisions/time-stretch.md) | WSOLA `time_stretch` / `pitch_shift` (the phase vocoder lost) |
| [png-filter-selection.md](../research/decisions/png-filter-selection.md) | PNG filters chosen per image, not per row |
| [imshow-backend.md](../research/decisions/imshow-backend.md) | X11 via `dlopen` for `imshow` / `waitKey` |
| [annotation-formats.md](../research/decisions/annotation-formats.md) | annotation model + interchange formats; ideas absorbed, zero code imported |
| [dnn-real-models.md](../research/decisions/dnn-real-models.md) | real-model selection for `dnn` (whisper-tiny ONNX packaging, preprocessing alignment) |
| [gui-x11-backend.md](../research/decisions/gui-x11-backend.md) | X11 window backend via `dlopen` (`run_x11`, headless-safe) |

License comparisons live under [`../research/comparisons/`](../research/comparisons/).
