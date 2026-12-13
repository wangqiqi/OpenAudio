# Decision: built-in speech annotation — model, formats, and pre-labeling

## Context

The project had no way to record *what happens when* in an audio file: no
segment/event classification, no word/character-level transcript, no speaker
turns. Users annotating speech corpora today reach for desktop tools
(Praat, ELAN, Label Studio, potato/labelit) whose output formats are
interchange standards but whose code is either closed or GPL/AGPL-class —
nothing vendorable under the project license policy (public domain / MIT /
MIT-0 in the default stack, see `3rdparty/README.md` and AGENTS hard rules
1–2).

SPRINT-10 therefore asked two questions: which *ideas* to absorb from the
GitHub annotation-tool ecosystem, and which *formats* to speak so that
annotations flow in and out of the tree without a proprietary lock-in.

## What was surveyed (2026-12-13, hands-on)

| Tool / spec | License | What was taken |
|-------------|---------|----------------|
| Praat TextGrid | public-domain spec | Tier model (interval/text tiers), the de-facto corpus interchange; long/short reader, long writer |
| ELAN | closed (freely usable) | Hierarchical tier *idea* only — no code, no file format support |
| Label Studio | Apache-2.0 | Label-set ("taxonomy") as an ordered per-tier vocabulary; keyboard-first editing flow; unified output document idea |
| CVAT | MIT | Timeline-lane interaction pattern (drag-create / drag-move / edge-resize) |
| potato / lysn / labelit | GPL / AGPL | Ideas only (speech-focused annotation UX); **no code, no formats** |
| stable-ts / MFA | MIT | Pre-labeling idea: ASR output seeded into an annotation document and corrected by hand; forced alignment itself deferred (needs a whisper-timestamp SPIKE) |
| NIST RTTM / CTM | public specs | Speaker-turn and word-timestamp interchange; written per spec, no third-party code |
| oa-gui-annotations v1 (in-tree, v1.3.0) | in-tree | Kept as a compatibility read path (point markers) |

Zero lines of third-party code were imported; the formats implemented are
public specifications (Praat's published TextGrid format, NIST's published
RTTM/CTM layouts) plus one native in-tree schema.

## Options considered (data model)

| Option | Verdict |
|--------|---------|
| Per-tool file formats only (TextGrid in/out) | Rejected: TextGrid drops label vocabularies and per-interval metadata, and has no native place for multi-kind tiers |
| ELAN .eaf | Rejected: closed format, undocumented internals; the hierarchical *idea* is absorbed instead |
| **In-tree `oa::annotation` Document + JSON v2 as source of truth** | **Chosen**: lossless native schema (tiers, kinds, label sets, per-interval meta); TextGrid/RTTM/CTM are lossy *projections* of it, JSON is the round-trip anchor |
| Vendor labelit / potato | Rejected: GPL/AGPL, violates the default-stack license policy |

## Decision

1. **New module `oa::annotation`** (`modules/annotation/`), depending only on
   `oa::core` — no audio, no GUI, headless-testable. Model: `Document` =
   `AudioInfo` + ordered `Tier`s; `Tier` = name + kind
   (`Span` / `Speaker` / `Transcription` / `Point`) + ordered `LabelSet` +
   ordered `Interval` list (`[start, end)` seconds; zero length = point
   marker; overlaps allowed — event tiers are polyphonic by design).
2. **Four exchange formats**, all from public specs or in-tree design:
   - **JSON v2** — native source of truth (`save_json` / `load_json`);
     deterministic key order, lossless (tiers, kinds, labels, meta).
   - **TextGrid** — Praat long/short read, long write; lossy by design
     (LabelSet and meta dropped; IntervalTier imports as `Span`).
   - **RTTM** — NIST speaker turns; label ↔ `<uniqueid>`, lossy (meta
     except `side` dropped).
   - **CTM** — NIST word timestamps; label ↔ `<token>`, `meta["confidence"]`
     survives when numeric.
   - **v1 line format** (in-tree legacy) — compatibility *read* only,
     migrated to a `Point` tier; the writer stays JSON.
3. **Editor in `oa::gui`** (`TierLane` + `AnnotationEditor`): the label
   palette is the LabelSet; interaction absorbs CVAT/Label Studio patterns
   (drag-create, drag-move, edge-resize, click-select, Tab tier cycling,
   1–9 label keys, Del delete, Space transport). No undo in v1 (recorded in
   ROADMAP). Window backends remain out of scope (SPRINT-11); the widgets
   are message-driven and headless-testable either way.
4. **Pre-labeling is assistive glue in the sample, not module code**:
   `oa::annotation` stays pure; `samples/annotator` wires `oa::analysis`
   energy VAD (segment spans into the `events` tier) and `oa::asr`
   (transcript words distributed over VAD speech time, character-count
   weighted) behind the same soft-dependency guards as the `player` sample's
   `audioio`. Because `oa::asr::Transcript` carries text without token
   timestamps, the ASR prefill is explicitly a *correction aid*; true forced
   alignment (stable-ts/MFA style) is a separate SPIKE, not shipped.
5. **Voiceprint boundary**: speaker turns (who spoke when, RTTM semantics)
   are in scope as data; voiceprint *embedding* is a model capability and
   out of scope — RTTM/speaker-tier output feeds external speaker-training
   pipelines as-is.

## Consequences

- Corpora toolchains interoperate: export TextGrid for Praat users, RTTM for
  diarization eval (NIST sclite-style tools), CTM for word-timestamp eval,
  JSON for in-tree programmatic work.
- Lossy projections are documented per format in the headers
  (`modules/annotation/include/oa/annotation/formats/*.hpp`); round-trip
  tests pin exact equality for JSON/TextGrid and epsilon equality for
  RTTM/CTM (second-granularity fields).
- License posture stays clean: public specs + in-tree code only; GPL/AGPL
  tools contributed interaction ideas and nothing else.