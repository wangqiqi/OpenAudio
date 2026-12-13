# Decision: X11 window backend for `oa::gui` (SPRINT-11)

## Context

`oa::gui` shipped (v1.3.0) as a headless-first, message-driven widget system:
painting goes to an abstract `Surface`, input flows through a lock-free
`MessageQueue`, and `App::step()` does exactly one dispatch round + one
repaint. Every behavior — including the SPRINT-10 annotation editor — is
verifiable without a display. What was missing is the window: the editor was
driven by injected messages and pixel dumps, not by a mouse.

The dev box runs a real X.Org server (`DISPLAY=:1`, `X11/Xlib.h`,
`libX11.so.6`, `Xvfb` for a bare second display), so a window backend can be
verified on a real display, not just asserted headlessly. CI stays headless,
so the backend must soft-skip there.

Constraints that decide this:

- **In-tree first / no link-time deps**: the default build may not grow a
  link dependency on X11; `dlopen("libX11.so.6")` is the established escape
  hatch (`highgui::imshow`, `audioio` ALSA).
- **Public-ABI rule**: no X11 types in `include/oa/**` (AGENTS hard rule 3).
- **`MessageQueue` has no mutex** by design (determinism, single-loop
  ownership). A window backend that posts from *another* thread would be a
  data race; the backend must either own the loop thread or gain a hook.
- **Audio is out of the gui module**: `OA_DEPS_gui = annotation;core`; the
  gui graph must not pull in `audioio`.

## Options

| Option | What it buys | Cost / risk |
|--------|--------------|-------------|
| **A. Private X11 backend inside `modules/gui`, `dlopen`, public pure-type API** (`x11_available()` / `run_x11()`) | a real interactive window for editor and player; zero link-time deps; headless → `NotImplemented`; X11 headers never leave `src/` | ~600 LOC of Xlib plumbing; Linux-only; WM edge cases (stacking, focus) are the user's desktop's business |
| B. Share code with `highgui::x11_window.cpp` | less duplicated loader boilerplate | the two needs are not isomorphic: imshow is one-shot RGB frames + `waitKey`; gui needs an RGBA surface, mouse/keys/resize, and an event loop that drives `App::step`. Sharing would couple two modules with different lifetimes |
| C. Vendor SDL2/GLFW | cross-platform, richer input | violates in-tree-first; heavy optional dep for the current Linux-only demand |
| D. Timers on a background thread posting into `MessageQueue` | "real" timer semantics for the playhead | data race on a lock-free deque; breaks the single-thread determinism contract |

## Decision

**A — private backend, own module, no code sharing with highgui.**

- `modules/gui/src/x11_backend.cpp` (+ `x11_keysym_map.hpp`) owns all Xlib
  plumbing behind `dlopen`. The public face is `include/oa/gui/x11.hpp`:
  `x11_available()` and `run_x11(App&, title, w, h, on_tick) -> Status`.
- `run_x11` **owns the event loop** on the calling thread: pump X events →
  post `Message`s → `app.step(surface)` → blit. `WM_DELETE_WINDOW` →
  `request_quit()`. `Expose` → focus + redraw; `ConfigureNotify` → surface
  resize (root relayout flows through `App::step` for free).
- **Keysym→ASCII is a pure function** (`keysym_to_ascii`), unit-testable
  without a display: Latin-1 printable direct, `Tab`/`BackSpace`/`Enter`/
  `Escape`/`Delete` special-cased to the editor's ASCII key contract.
- **`on_tick` hook instead of a timer thread** (rejects D): the optional
  callback runs on the loop thread at the top of every iteration. It is the
  sanctioned place to post timed messages — `player --window` throttles
  wall-clock playhead `Timer` posts (~30 Hz) inside the hook, keeping the
  queue single-threaded. The header documents the no-mutex contract.
- **Headless safety**: non-Linux or no loadable `libX11`/`DISPLAY` →
  `x11_available()` false and `run_x11` returns `NotImplemented` with an
  explicit message; samples exit non-fatal with a clear error; the
  `oa_test_gui_x11` live branch soft-skips without a display.
- **Audio boundary**: the editor's `Space` stays playhead-transport semantics
  with no sound; real playback lives in `player`'s `audioio` path
  (`stop_and_join` feed thread + drain/release on exit). The gui graph gains
  no audio dependency.

Rejected B on purpose: a small amount of duplicated dlopen boilerplate is
cheaper than coupling `gui` to `highgui` (or extracting a third shared
loader) for two consumers with different event models. If a third consumer
ever appears, revisit the shared-loader extraction then.

## Consequences

- `oa_gui` gains a runtime `dlopen` of `libX11.so.6` and nothing else; the
  default build has no X11 link edge, and Windows/macOS simply answer
  `NotImplemented` (follow-up when demand exists).
- The editor becomes truly interactive: drag-create/move/resize, keyboard
  flow, and the player gain live wall-clock transport, both reachable from
  `annotator --window` / `player --window` with graceful headless fallbacks.
- Environment findings recorded for future window work on this class of
  machine (they shaped the verification harness, not the shipped code):
  `libXtst` is broken here (`XTestQueryExtension` segfaults; motion/button
  injection still works, keys must go via `XSendEvent`, which the pump
  accepts because it ignores `send_event`); libX11's default error handler
  kills the process, so the backend installs a print-and-continue handler;
  `XStringToKeysym`'s name table is unreliable ("tab" → NoSymbol), hence the
  manual keysym map. Verification runs on a bare `Xvfb :99` for deterministic
  input injection and on `:1` for WM-compatibility smoke.
- `MessageQueue` stays lock-free and single-owner; any future backend that
  wants true async timers must extend the hook contract, not the queue.

## Follow-up

- Out of scope here (ROADMAP): SDL/Windows/macOS backends, touch/multi-point,
  HiDPI per-screen scaling, editor undo/redo, multi-window.