# Decision: X11 via `dlopen` for `highgui::imshow`

## Context

`highgui::imshow` has been declared since the first skeleton but returns
`NotImplemented` ("no window backend in v0.1"). The rest of highgui is
real: `renderWaveform` / `renderSpectrogram` / `renderMel` build `Image`s
and the in-tree PNG writer stores them, which is what the gallery and the
tests use. Opening a window is the one platform piece still missing, and
the roadmap pins it to v1.x with a spike: X11-via-`dlopen` versus a
headless-first API.

Constraints that decide this:

- **In-tree first**: no SDL/GLFW/Qt vendor for a window; the default build
  may not grow a link-time dependency.
- **CI is headless** (Linux runner, macOS runner, Windows runner); anything
  that opens a window must soft-skip there.
- The dev box has `X11/Xlib.h` and `libX11.so.6`, and `DISPLAY=:1`, so the
  Linux path can be verified for real without installing anything.
- License: Xlib is MIT, and `dlopen` keeps even the link edge out of the
  public ABI — consistent with how `audioio` already loads ALSA.

## Options

| Option | What it buys | Cost / risk |
|--------|--------------|-------------|
| **A. X11 via `dlopen`** | a real window, `waitKey` event loop, zero link-time deps, Linux-only, testable on a real display | ~350 LOC of Xlib plumbing; needs key/close handling; other platforms stay `NotImplemented` |
| B. headless-first (`imshow` renders and writes PNG) | trivial, zero platform code | it is not a window; no `waitKey`; breaks the OpenCV-shaped API contract downstreams expect |
| C. vendor SDL2/GLFW | cross-platform windows with little code | violates in-tree-first; ships a heavy optional dependency for one function |

## Decision

**A — X11 via `dlopen`**, implemented as `modules/highgui/src/x11_window.cpp`
with the Xlib symbols resolved at runtime (`XOpenDisplay`, `XCreateSimpleWindow`,
`XMapWindow`, `XPutImage`, `XNextEvent`, `XDestroyWindow`, `XFlush`, …).
It slots behind the existing signatures:

- `imshow(win, image)` — create-or-reuse a window per name, convert the RGB
  `Image` to a 32-bit XImage, map it.
- `waitKey(delay_ms)` — pump `Expose` / `ClientMessage` (close) events for
  `delay_ms` (`<= 0` blocks until a key or close), return the key code or -1.
- When `XOpenDisplay` fails (headless CI) both stay non-fatal: `imshow`
  returns `NotImplemented` with a clear "no X display" message, so tests can
  soft-skip and the PNG path keeps working.

The headless rendering path stays as is — `imwrite` is still the way to
produce artifacts in CI and the gallery; `imshow` never becomes the only way
to see an image.

## Consequences

- `highgui` gains no new link dependency; `libX11` is only a runtime
  `dlopen` target, same pattern as `libasound`.
- Windows/macOS `imshow` remain `NotImplemented` until a backend lands; the
  decision record is the place to add that follow-up.
- The test asserts the window path only when `DISPLAY` is set and X11
  loads; on CI it soft-skips (mirroring the `audioio` device tests).
- A teardown hazard to respect: Xlib needs `XCloseDisplay` on the last
  window, and doing it from a static destructor repeats the Windows
  DLL-detach class of bug — keep the display handle in a process-lifetime
  singleton, like the thread pool.

## Follow-up TASK

`TASK-006` — implement `x11_window.cpp` (dlopen table, window reuse,
`waitKey`, headless fallback) + a `DISPLAY`-gated test; keep the error text
for a missing display explicit.
