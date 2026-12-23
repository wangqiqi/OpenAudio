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
| [review-2026-12.md](review-2026-12.md) | December 2026 review findings and dispositions |
| [decisions.md](decisions.md) | Decision summary ledger: key design decisions behind shipped behavior (choices, alternatives, costs, versions) |

Design and decision records behind shipped features (in-tree DSP
ownership, per-channel STFT, WSOLA vs phase vocoder, PNG filter
selection, X11 backends, annotation formats, real-model selection,
license comparisons) historically lived in the maintainer-local
`.growing/research/` directory, intentionally **not part of this
repository**; the key decisions are summarized in
[decisions.md](decisions.md). The behavior those decisions describe is
documented in [modules.md](modules.md) and the
[CHANGELOG](../CHANGELOG.md).
