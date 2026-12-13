# `oa::gui` — message-driven widgets, headless by design

`oa::gui` is OpenAudio's in-tree GUI foundation: a small message-driven widget
system plus an `App` runtime, built so that **every behavior is testable without
a display**. It powers the [`player`](../samples/player/audio_player.cpp) sample
(waveform + annotations + transport over `audioio`), and it is the seed for a
future window backend.

Design goals, in order:

1. **Headless first.** Painting goes to an abstract `Surface`; the shipped
   `RasterSurface` (RGBA buffer) lets tests assert exact pixels and lets CI run
   whole UIs. A window system is just another `Surface` implementation.
2. **Message-driven.** Widgets never call the app directly. Input sources post
   `Message`s; the app loop dispatches them down the widget tree. This is the
   idea `oa::gui` absorbs from [GuiLite](#relation-to-guilite) — see below.
3. **Deterministic.** Integer math for all mapping/rendering, no clock inside
   the library, and `App::step()` does exactly one dispatch round + one repaint.
4. **Repo conventions.** C++17, no exceptions (errors via `Status`), namespace
   `oa::gui`, target `oa_gui`, depends only on `core`.

## Architecture

```text
input sources ──post──▶ MessageQueue ──▶ App::step/run ──▶ Widget tree
   (backend,                  (FIFO)        │                 │
    timers,                                   │          hit-test + paint
    callbacks)                                 ▼                 ▼
                                        exactly one        Surface (RGBA /
                                         repaint/step       future window backend)
```

- **`Message` / `MessageQueue`** — plain data (`type`, `pos`, `button`, `key`,
  `user_int`, `user_data`) through a FIFO. `MessageType`: `None`, `Paint`,
  `MouseMove`, `MouseDown`, `MouseUp`, `KeyDown`, `Timer`, `Quit`, `User`.
- **`Widget`** — absolute bounds in surface coordinates, `visible_`/`enabled_`,
  virtual `hit_test()` / `handle_message()` / `paint()`. `paint_tree()` skips
  invisible widgets, pushes a clip rect per widget, paints self then children
  (add order = paint order; last child is topmost).
- **`Container`** — owns children (`add(std::unique_ptr<Widget>)`). Positional
  messages dispatch **capture-first** (a child reporting `captures_mouse()` —
  e.g. a pressed Button or a dragging Slider — gets the event even outside its
  bounds), then reverse hit-test order with fall-through. **Non-positional
  messages (`Timer`/`User`/`Quit`) go to the root only** — an app's root widget
  is where application messages are interpreted.
- **`Surface`** — `fill` / `fill_rect` / `set_pixel` + a clip stack;
  `RasterSurface` adds `pixel_at()` / `data()` for assertions and dumps.
- **`App`** — owns the root widget and the queue:
  - `step(surface)` — dispatch the messages posted so far (FIFO snapshot taken
    at entry, so a handler that posts its own messages can never make `step()`
    spin), then repaint the root exactly once. A `Quit` message ends dispatch:
    messages behind it are dropped and later steps are no-ops. Each step also
    sizes the root widget to the whole surface (root = window), so apps never
    size it by hand — an unsized root would clip its subtree away and paint
    nothing.
  - `run(surface)` — keep stepping until the queue drains or `Quit` arrives.
  - `request_quit()` — posts `Quit`.

### Widgets shipped

| Widget | Notes |
|--------|-------|
| `Label` | static text via the built-in 5×7 font (`font::draw`) |
| `Button` | press/release/click; captures the mouse while pressed; `set_on_click` |
| `Slider` | horizontal, integer range; drag captures; `set_on_change` fires **only on user drags** (`set_value` is silent — no feedback loops) |
| `StackContainer` | horizontal/vertical equal-split layout with spacing; auto-relayout on bounds/orientation change |
| `WaveformView` | borrowed `AudioBuffer`; per-column peak envelope (deterministic integer mapping); playhead cursor |
| `AnnotationLayer` | borrowed timeline buffer for frame↔column mapping; click-to-add / near-click-to-remove markers; `set_on_changed` fires only on click-driven edits |

Widget callbacks (`set_on_click`, `set_on_change`, …) are the bridge from
widget-land to app-land: the idiomatic wiring is *callback posts a `User`
message*, and the root widget interprets it (see the player sample).

## Annotation file format — `oa-gui-annotations v1`

`save_annotations(path, layer)` / `load_annotations(path, layer)` (free
functions in `oa::gui`, declared in `annotation_layer.hpp`):

```text
# oa-gui-annotations v1
17088 first note
20480
```

- Line 1 must be exactly `# oa-gui-annotations v1` (unknown version → error).
- One `<frame>[ <text>]` line per annotation: frame = decimal int; text = the
  rest of the line (may be empty; no separator written when empty).
- `#` comments and blank lines are ignored; CRLF accepted.
- CR/LF inside text are sanitized to spaces on save (one line per annotation).
- `load` **replaces** the model and re-sorts by frame; on any error the model
  is left untouched. Errors via `Status` — nothing throws.

## Playback integration (sample level, not library)

`oa::audioio::AudioPlayer` exposes `open`/`write`/`drain`/`release` — no
position, pause or stop API — and the player sample deliberately does not
change that. The tradeoffs, recorded here and in the sample header:

- **Playhead = wall-clock estimate.** Each play/seek re-anchors
  `(frame, clock)`; the cursor is `anchor_frame + (now − anchor_ms) · rate /
  1000`. The clock is injectable, so the `--demo` run is fully deterministic.
- **Best-effort transport.** A feed thread writes the WAV in 2048-frame chunks
  (`view_shared` + blocking `write`); pause/seek take effect at chunk
  boundaries (≈128 ms @ 16 kHz), and audio already inside the device still
  plays out (no flush API).
- **Soft skip.** No device (or no `audioio` in the build — it is not in the
  default `BUILD_LIST`) → the sample prints a note and keeps running; UI,
  playhead and annotations are unaffected.

## Relation to GuiLite

`oa::gui` absorbs three design ideas from
[GuiLite](https://github.com/68244788/GuiLite) (Apache-2.0):

1. a **posted-message event loop** (all interaction flows through a queue the
   app dispatches),
2. a **widget tree with virtual paint / hit-test**, and
3. a **surface abstraction** that decouples painting from window systems.

**No GuiLite code is used** — the implementation is written from scratch under
OpenAudio conventions (Status/StatusOr error handling, no exceptions, repo
module layout, hand-built pixel assertions). Because no code was copied,
GuiLite's Apache-2.0 obligations are not triggered; the credit here is a
courtesy for the ideas, which are the interesting part. If that ever changes
(even a single copied line), the license must be re-evaluated per the
[hard rules](../AGENTS.md) before merging.

## Future work (out of SPRINT-09 scope)

- Window backend (X11/SDL via `dlopen`, mirroring the `highgui` `imshow`
  pattern) implementing `Surface` + posting real input messages.
- Themes / skins, touch & multi-point input.
- Richer annotation editing (region drawing, undo), multi-track annotations.