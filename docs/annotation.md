# `oa::annotation` — speech annotation: model, formats, editor

`oa::annotation` is OpenAudio's built-in answer to "what happens *when* in this
recording": segment/event classification, word- or character-level transcripts,
and speaker turns — stored in one document, exported to the interchange
formats corpora toolchains already speak. It pairs with the `oa::gui`
annotation editor (`TierLane` / `AnnotationEditor`) and the
[`annotator`](../samples/annotator/annotator.cpp) sample that wires the whole
flow: load → VAD/ASR pre-label → correction → export.

Design origin and license posture (internal decision record) — the tier
model absorbs Praat TextGrid and ELAN *ideas*, the label palette
absorbs Label Studio's taxonomy idea, the drag interactions absorb CVAT-style
lanes; **zero third-party code**, all formats are public specs (Praat, NIST)
or the in-tree JSON v2 schema.

## The data model

```text
Document = AudioInfo {path, sample_rate, duration_sec} + ordered Tier[]
Tier     = name + kind + LabelSet + ordered Interval[]
Interval = {start, end} seconds, half-open [t0, t1), label, meta map
```

- **`TierKind`** carries the annotation *shape*:
  - `Span` — segment / event classification ("speech", "dog bark");
  - `Speaker` — speaker turns, RTTM semantics (one label per turn);
  - `Transcription` — word / character-level tokens;
  - `Point` — zero-length markers (`start == end`), the v1 line-format home.
- **`LabelSet`** is an ordered per-tier vocabulary (the editor's palette).
  Empty = free-form. Importers stay permissive: unknown labels are accepted,
  not rejected.
- **Overlaps are legal** (event tiers are polyphonic by design);
  `Document::validate()` checks structure only (unique tier names, sorted
  intervals, non-negative times).
- Queries: `intervals_at(t)`, `spans_overlap(tier, a, b)`; edits:
  `add_interval` / `remove_interval` / `move_interval` keep the sort order.

Times are **seconds** everywhere; the module depends only on `oa::core` — no
audio, no GUI, headless-testable.

## Formats

| Format | Direction | Lossless? | Notes |
|--------|-----------|-----------|-------|
| JSON v2 | read + write | **yes** | native source of truth; deterministic key order, 2-space indent |
| v1 line format | read only | yes (as points) | legacy `oa-gui-annotations` file → `Point` tier; `meta["frame"]` keeps the original frame |
| TextGrid | read (long+short) + write (long) | no | Praat standard; LabelSet and meta dropped; IntervalTier imports as `Span` |
| RTTM | read + write | no | NIST speaker turns; label ↔ `<uniqueid>`; only `meta["side"]` survives |
| CTM | read + write | no | NIST word timestamps; label ↔ `<token>`; `meta["confidence"]` survives when numeric |

JSON is the round-trip anchor: TextGrid/RTTM/CTM are lossy *projections* of
the document, so a JSON file always restores exactly what was saved. The
per-format mapping tables live in the headers
(`modules/annotation/include/oa/annotation/formats/*.hpp`); round-trip tests
pin exact equality for JSON/TextGrid and epsilon equality for RTTM/CTM
(second-granularity fields).

```cpp
#include <oa/annotation/annotation.hpp>

oa::annotation::Document doc;
doc.audio().path = "clip.wav";
doc.audio().sample_rate = 16000;
doc.audio().duration_sec = 4.0;

oa::annotation::Tier events;             // segment classification
events.name = "events";
events.kind = oa::annotation::TierKind::Span;
events.labels.labels = {"speech", "noise"};
doc.add_tier(std::move(events));

oa::annotation::Interval iv;             // one marked span
iv.start = 0.5;
iv.end = 1.5;
iv.label = "speech";
doc.add_interval("events", std::move(iv));

oa::annotation::save_json("doc.json", doc);
oa::annotation::save_textgrid("doc.TextGrid", doc);  // for Praat users
```

## The editor (`oa::gui`)

`AnnotationEditor` stacks a `WaveformView` (click = move playhead), one
`TierLane` per tier, a label palette (the active tier's `LabelSet`) and a
status line. `TierLane` maps seconds onto the lane width right of a 50 px name
gutter, with deterministic integer geometry:

- **drag empty space** → create an interval (label = current palette pick);
- **drag a block body** → move it (clamped to the clip);
- **drag a block edge** (4 px grab zones) → resize;
- **click** → select; **gutter click** → activate that tier;
- keyboard: `Tab` cycles tiers, `1`–`9` pick labels, `Del`/`Backspace`
  deletes the selection, `Space` toggles the playhead transport
  (`Timer` ticks advance it 0.1 s, looping at the end), `Ctrl+Z`/`Ctrl+Y`
  undo/redo (SPRINT-12 command stacks — see `docs/gui.md`).

Undo/redo landed in SPRINT-12. The widgets are message-driven and fully
headless-testable (`tests/unit/test_gui_annotation_editor.cpp` pins the
geometry with pixel assertions); the interactive mouse session runs through
the gui module's X11 window backend (`annotator --window`, SPRINT-11) — the
editor needed no change when it landed.

## The `annotator` sample

`samples/annotator/annotator.cpp` (group `gui`) runs the whole pipeline
headlessly:

```text
annotator [wav] [--vad] [--asr] [--model dir]
           [--load doc] [--save out] [--export fmt [path]]
           [--demo] [--out frame.ppm] [--window]
```

- `--vad` — energy VAD (`oa::analysis`) cuts speech segments into the
  `events` tier (`label "speech"`, `meta["src"]="vad"`).
- `--asr` — whisper-tiny (`oa::asr`) transcribes and distributes the words
  over the VAD speech time, character-count weighted, then each internal word
  boundary is snapped to the nearest energy valley (`oa::analysis::energyValleys`)
  within 0.15 s (`meta["src"]="asr"`). `oa::asr` returns text without token
  timestamps, so this is a *correction aid*, not an alignment; word-level
  forced alignment is adjudicated in
  [`docs/decisions.md` § forced alignment](decisions.md#char-level-forced-alignment--route-a-no-production-route-b-only-in-tree)
  (route A measured inside the frozen no-production band — archived; route B
  energy-valley snapping is the only in-tree path). Without an asr-enabled build (or a model bundle) `--asr`
  soft-skips with a note — same guard pattern as the `player` sample's
  `audioio`. An asr build that *fails at runtime* (model load or
  inference error) is not soft: `annotator` reports the message and
  exits with rc=1 — prefill was explicitly requested and silently
  continuing without it would mislead the correction pass.
- `--window` — open the interactive annotation editor in the X11 window
  backend (SPRINT-11). No display → the backend's `NotImplemented`
  propagates as a non-zero exit (the headless `--demo` path stays the
  default). Alternative session mode to `--demo`.
- `--load` / `--save` / `--export` — format by extension
  (`.json` / `.txt` / `.TextGrid` / `.rttm` / `.ctm`).
- `--demo --out frame.ppm` — a scripted, deterministic editor session:
  every interaction is an injected `Message` (gutter click, drag-create,
  drag-move, number keys, `Tab`, `Space`/`Timer`), so CI gets a rendered
  frame with no display.

The default starter document covers the three shapes a speech corpus needs:
`events` (Span: speech/noise), `speaker` (Speaker: spk1/spk2), `words`
(Transcription: free-form).

## Relation to other tools

Credit where due, in ideas only: Praat TextGrid (tier model, interchange),
ELAN (hierarchical tiers — idea only, closed format), Label Studio (label
taxonomy, keyboard flow), CVAT (timeline-lane drag interactions), stable-ts /
MFA (ASR-seeded pre-labeling), NIST (RTTM/CTM specs). GPL/AGPL speech
annotators (potato, labelit, lysn) contributed UX ideas and nothing else —
see the decision document for the full survey and license table.