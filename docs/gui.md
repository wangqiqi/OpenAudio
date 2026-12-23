# `oa::gui` — message-driven widgets, headless by design

`oa::gui` is OpenAudio's in-tree GUI foundation: a small message-driven widget
system plus an `App` runtime, built so that **every behavior is testable without
a display**. It powers the [`player`](../samples/player/audio_player.cpp) and
[`annotator`](../samples/annotator/annotator.cpp) samples (waveform +
annotations + transport over `audioio`; drag/keyboard annotation editing), and
— since SPRINT-11 — an in-tree **X11 window backend** turns both into real
interactive windows while the headless path stays the testing default.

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
                                         repaint/step       X11 window backend)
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

Free functions: `draw_help_overlay` (in `oa/gui/help_overlay.hpp`) paints a
deterministic bottom key-help strip over any surface; the `player` and
`annotator` windows toggle it with the `?` key.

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

## Window backend — X11 via `dlopen` (SPRINT-11)

Since SPRINT-11 the gui module ships a real window backend for Linux, in the
same `dlopen` shape as `highgui::imshow` and the ALSA path in `audioio`:
`libX11.so.6` is resolved at runtime, so the default build has **no
link-time X11 dependency** and no X11 type ever reaches `include/oa/**`
(hard rule 3). Since v1.10.0 (SPRINT-003) the `dlopen`/`dlsym` mechanics
are shared with highgui through `internal/oa_internal/x11_dlopen.hpp`, and
`run_x11` dispatches through a module-private `WindowBackend` interface
(`src/window_backend.hpp`) — a future second backend implements that
interface (ADR first, see [decisions.md](decisions.md)); the loop and the
input mapping stay per-backend. The implementation lives in
`modules/gui/src/x11_backend.cpp`;
the public face is `include/oa/gui/x11.hpp`:

- `bool x11_available()` — true when a window can be opened (Linux, loadable
  `libX11.so.6`, openable `DISPLAY`). Headless answers false; callers
  soft-skip or report a clear error (the audioio device pattern).
- `Status run_x11(App& app, const std::string& title, int width = 640,
  int height = 400, const std::function<void()>& on_tick = nullptr)` — opens
  the window and **owns the event loop** on the calling thread: X events are
  posted as `Message`s, each round dispatches them and repaints the root into
  the window surface, and the result is blitted (`XPutImage`, visual-aware
  channel scaling). `WM_DELETE_WINDOW` → `request_quit()`; `Expose` → focus +
  redraw; `ConfigureNotify` → surface resize (the root relayout flows through
  `App::step` for free). No display → `NotImplemented` with an explicit
  message; non-positive sizes → `InvalidArg`.

Input mapping is small and pure: mouse press/release/motion → `MouseDown` /
`MouseUp` / `MouseMove` (button 0/1/2), keysyms → ASCII through a unit-tested
pure function covering the editor's key contract (`Tab`, `Space`, `Delete`,
`Backspace`, `Enter`, `Escape`, digits, Latin-1 printables). Ctrl+letter
compresses to its C0 code **before** the printable-range branch (`Ctrl+Z` →
26, `Ctrl+Y` → 25 — the terminal convention); the pump reads
`XkbState`'s `ControlMask` and passes it into the mapper, so the backend
never needs to know the application's key contract.

**`on_tick` is the sanctioned timer channel.** `MessageQueue` is a lock-free
FIFO owned by the loop thread, so nothing outside that thread may post. The
optional `on_tick` hook runs on the loop thread at the top of every iteration;
samples that want wall-clock motion throttle inside it and post `Timer`
messages from there (`player --window` posts ~30 Hz for the live playhead).

Samples opt in with a `--window` flag (mutually exclusive with `--demo`):
`annotator --window` runs the interactive annotation editor,
`player --window` runs the transport with `Space` = play/pause and a
live waveform cursor. Both fail gracefully (clear error + non-zero exit) when
no display is available. Design rationale, rejected options (code sharing
with highgui, a background timer thread) and the machine-specific X quirks
that shaped verification are summarized in
[`docs/decisions.md` § gui window backend](decisions.md#oa-gui-window-backend--private-x11-run_x11)
(the full research record was maintainer-local, not part of this
repository).

## Annotation editor — undo/redo (SPRINT-12)

Since SPRINT-12 the annotation editor can take things back. Every committed
edit — drag-create, drag-move, drag-resize, `Delete` — emits an `EditRecord`
(`kind`, `tier_name`, the pre-edit index, the `Interval` before and after)
through `TierLane::set_on_commit`; the editor stacks them (capped at 256) and
undoes by applying the inverse operation:

| Kind | undo | redo |
|------|------|------|
| `Create` | remove the `after` interval | re-add it |
| `Remove` | re-add the `before` interval | remove it |
| `Move` / `Resize` | remove `after`, re-add `before` at the recorded index | mirror |

Keys: `Ctrl+Z` undo, `Ctrl+Y` redo (`oa::gui::keys::kCtrlZ` = 26,
`kCtrlY` = 25; the X11 pump derives them from `ControlMask` + letter
keysyms). Public surface: `undo()` / `redo()` / `can_undo()` / `can_redo()` /
`undo_depth()` / `redo_depth()`.

Documented v1 semantics:

- **Value-match inverse.** The inverse finds the interval by start/end/label
  rather than by id; if the same interval exists twice (duplicate labels on
  identical bounds) the wrong twin may be consumed. Accepted for v1 — the
  editor has no stable interval ids yet.
- **Stale records are consumed, not applied.** If the target interval is
  gone (deleted another way), the record pops and is dropped; it is not
  re-pushed onto the redo stack.
- **A new commit clears the redo tail**, matching every other editor.
- **`set_document` clears both stacks** — undo never crosses document loads.
- **Selection is cleared** after undo/redo; view state (active tier, label
  filter, playhead) is deliberately **not** undoable.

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

## Future work

- Window backends beyond X11 (SDL/Windows/macOS), touch & multi-point input,
  HiDPI per-screen scaling — a second backend implements the private
  `WindowBackend` interface (ADR first, see [decisions.md](decisions.md)).
- Themes / skins.
- Richer annotation editing (region drawing, multi-track annotations);
  undo/redo landed in SPRINT-12 (see above).