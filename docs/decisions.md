# OpenAudio decision summary

This file is the committed ledger of **key design decisions behind shipped
behaviour**: for each decision, what was chosen, what lost, what it costs,
and where it shipped. Full research records (surveys, spike data,
comparisons) historically lived in the maintainer-local `.growing/research/`
directory — intentionally not part of this repository (see AGENTS.md hard
rule 6); that local-only copy is no longer available. This file is the
public, recoverable substitute: decisions plus the facts that decided them,
not research-process data. Per-feature behaviour is documented in
[modules.md](modules.md), [gui.md](gui.md), [annotation.md](annotation.md)
and the [CHANGELOG](../CHANGELOG.md).

## Time-stretch / pitch-shift — WSOLA, not a phase vocoder

- **Decision:** ship WSOLA as `dsp::time_stretch` (change duration without
  moving pitch; rate 1 returns the input bit for bit; multichannel keeps one
  timing) and `dsp::pitch_shift` (duration-preserving).
- **Rejected alternative:** a phase vocoder — prototyped first and "lost on
  timbre and on polyphonic material".
- **Cost:** the timbre/polyphonic loss on record is the bar any second engine
  must beat, not repeat. WSOLA is clean to 0.25x–3x; rates beyond that range
  stay a deferred option behind the same signature. `pitch_shift` holds
  ±1.4 cents on a synthetic 20-partial tone.
- **Status:** base WSOLA shipped in v0.9.0; transient protection extended in
  v1.0.1 (onset-locked slow-down, transient-aware window switching — clean
  to 0.25x~3x, goldberg integration test; `pitch_shift` spot-checked
  ±2 octaves).

## dnn real models — whisper-tiny through `oa::dnn`

- **Decision:** real inference goes only through the `oa::dnn` compat layer;
  the ORT backend lives in a private `.cpp` behind `WITH_ONNXRUNTIME`
  (never the default build), pinned by a 1x3 identity-model test. asr runs
  whisper-tiny end-to-end: exact-match log-mel frontend, encoder/decoder
  sessions, BPE tokenizer, greedy decode.
- **Rejected alternatives:** reimplementing an inference engine (forbidden,
  AGENTS.md hard rule 4); TTS on the default stack (its G2P/espeak-ng
  frontend is GPL/LGPL-class — deferred); a small permissive ONNX generation
  candidate (none found — recorded as a finding).
- **Cost:** ORT is an opt-in external dependency; tests and samples
  soft-skip when the model bundle is absent. The optimisations this path
  forced along the way are part of its price: cached-twiddle non-pow2 DFT
  (~12× preprocess, ~3.5× end-to-end), Bluestein chirp-z for `n_fft=400`
  (~7.5×, bit-identical output), session reuse via `asr::Recognizer`
  (~1.0 s → ~0.68 s per repeated call).
- **Status:** ORT backend shipped in v1.0.1; whisper-tiny end-to-end in
  v1.2.0; model families (timestamps, silero VAD, sherpa zipformer offline +
  streaming, piper voices) in v1.9.0.

## `imshow` X11 backend — dlopen in-tree, headless → `NotImplemented`

- **Decision:** `highgui::imshow` / `waitKey` get a Linux X11 backend that
  loads Xlib via `dlopen` — in-tree, no link-time dependency; windows are
  reused by name; `waitKey` pumps events for the requested delay and returns
  the X keysym (or -1).
- **Rejected alternatives:** a link-time X11 dependency (the default build
  must stay X11-free); heavier viz stacks (in-tree first).
- **Cost:** Linux/X11 only — a missing display reports `NotImplemented`, so
  headless CI and the macOS/Windows builds soft-skip.
- **Status:** shipped in v1.0.1.

## `oa::gui` window backend — private X11 (`run_x11`)

- **Decision:** `oa::gui` grows its own X11 backend — a `run_x11` event loop
  (posted-message dispatch, `XPutImage` blit, `WM_DELETE_WINDOW`,
  ConfigureNotify resize), a pure keysym→ASCII input mapper (Ctrl+letter
  compresses to its C0 code), and the `on_tick` timer hook as the sanctioned
  timer channel; no display → `NotImplemented`. No event-loop code is shared
  with highgui: the two backends run different event models (gui's
  message-driven widget loop vs highgui's per-`waitKey` pump).
- **Rejected alternatives:** sharing highgui's backend or extracting shared
  event-loop code between the two — deferred until a third consumer exists.
- **Cost:** deliberate duplication of the event loop. Fact update after
  SPRINT-003 (v1.10.0): the dlopen/dlsym mechanics are now shared through
  `internal/oa_internal/x11_dlopen.hpp` (TASK-329), and `run_x11` dispatches
  through a module-private `WindowBackend` interface (TASK-330) — so a future
  second backend (Wayland, Win32) implements that interface (ADR first).
  What stays private per backend is the loop and input mapping.
- **Status:** shipped in v1.5.0 (SPRINT-11, with `annotator --window` /
  `player --window`); converged in v1.10.0 (SPRINT-003). See
  [gui.md](gui.md).

## Multichannel STFT — per-channel API, mono path untouched

- **Decision:** per-channel transforms — `stft_channels` /
  `stft_complex_channels` return one spectrogram per input channel (no
  downmix; each entry is exactly what the mono transform gives for that
  channel alone) and `istft_channels` inverts them to an interleaved
  multichannel buffer.
- **Rejected alternatives:** downmixing to mono (destroys per-channel
  information); redesigning the mono transform signatures (public API
  stability — mono output is golden-pinned and must not move).
- **Cost:** multichannel is N mono transforms sharing one
  "padded mono → spectrum" kernel — cost and memory scale linearly with
  channel count; no cross-channel optimisation.
- **Status:** shipped in v0.9.0 (C API `oa_stft_channels` /
  `oa_stft_complex_channels` / `oa_istft_channels` in the same release).

## PNG in-tree deflate — two whole-image filter strategies + palette

- **Decision:** `imwrite` PNGs go through an in-tree deflate encoder
  (`highgui/deflate.cpp`: LZ77 with lazy matching, dynamic Huffman blocks,
  zlib-wrapped). Each image is encoded under **two whole-image scanline
  filter strategies** — unfiltered, and per-row smallest-sum — and the
  smaller stream is kept. At ≤256 colours a `PLTE` index stream is emitted
  when it beats truecolor.
- **Rejected alternatives:** vendoring zlib or libpng (hard rule 1: in-tree
  first); the classic per-row minimum-sum rule alone — it left colormap
  images 13 % larger.
- **Cost:** an owned encoder is permanent maintenance surface; encoding is
  single-threaded (~10 ms for 640x360); large images need manual 1 MiB IDAT
  chunking.
- **Status:** deflate shipped in v0.9.0 (`oa_mel.png` 692 KB → 61 KB);
  palette PNGs in v1.0.1 (mel 66 KB → 47 KB, pixel-identical).

## Annotation formats — JSON v2 source of truth + TextGrid / RTTM / CTM

- **Decision:** the native source of truth is the in-tree **JSON v2**
  format (lossless, deterministic key order); Praat **TextGrid**, NIST
  **RTTM** and NIST **CTM** are lossy projections for interchange; the v1
  line format is a read-only compat path.
- **Rejected alternatives:** TextGrid-as-native (lossy for LabelSet and
  meta); adopting ELAN / Label Studio / CVAT formats (closed or
  third-party-controlled — ideas absorbed, zero code imported).
- **Cost:** every interchange format drops information (TextGrid drops
  LabelSet and meta; RTTM keeps only `meta["side"]`; CTM keeps numeric
  `meta["confidence"]`); importers stay permissive — unknown labels are
  accepted, not rejected.
- **Status:** shipped in v1.4.0 (model + four formats + editor + `annotator`
  sample). See [annotation.md](annotation.md).

## Char-level forced alignment — route A no-production, route B only in-tree

- **Decision:** the annotator `--asr` prefill distributes transcript words
  over VAD speech time (character-count weighted) and snaps each internal
  word boundary to the nearest energy valley (`oa::analysis::energyValleys`,
  within 0.15 s) — **route B**, a heuristic correction aid, not an
  alignment. **Route A** (whisper cross-attention word alignment) is
  adjudicated **no production** and archived.
- **Rejected alternative:** route A3 — the `whisper-tiny_timestamped`
  bundle exposes `cross_attentions.0..3` in-graph (post-softmax), zero
  torch and no graph surgery; the official alignment heads land on layers
  2–3.
- **Cost:** the zero-torch prototype measured **201.8 ms** overall
  word-start MAE against two CC0 goldens (110.0 ms continuous speech /
  293.6 ms pause-dense — tiny-model attention smears into pauses): inside
  the frozen 200–500 ms no-production band, 1.8 ms above the line;
  thresholds were not relaxed. Route B is heuristic — boundary candidates,
  not an alignment guarantee. A restart would point the same prototype at
  whisper-base/small.
- **Status:** route B shipped in v1.7.0 (SPRINT-13); route A adjudicated
  v1.8.1 (SPRINT-16, documentation-only). See [annotation.md](annotation.md).