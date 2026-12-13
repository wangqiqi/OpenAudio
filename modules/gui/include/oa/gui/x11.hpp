#pragma once

#include "app.hpp"

#include <oa/core/core.hpp>

#include <functional>
#include <string>

namespace oa {
namespace gui {

// X11 window backend (Linux only; libX11 is loaded at runtime with dlopen,
// the same pattern highgui and audioio use). This header never mentions X11
// types (public-ABI rule); the implementation lives in
// modules/gui/src/x11_backend.cpp.

/// True when a window can be opened: Linux, libX11.so.6 loadable, and a
/// DISPLAY can be opened. Headless environments answer false — callers
/// should soft-skip or report a clear error (the audioio device pattern).
bool x11_available();

/// Opens an X11 window for the app's root widget and runs the event loop:
/// X events are posted as messages into app.queue(), each round dispatches
/// them, repaints the root into the window surface, and blits the result.
/// The loop ends when the app quits (a Quit message or app.request_quit())
/// or the window is closed (WM_DELETE_WINDOW). `width`/`height` seed the
/// window size; App::step re-syncs the root to the surface every round, so
/// window resizes flow through for free.
///
/// Single-threaded: call from the app's owning thread; the backend spawns
/// no threads. Returns NotImplemented when no display is available (see
/// x11_available()); InvalidArg on non-positive sizes.
///
/// `on_tick` is optional and runs on the event-loop thread at the top of
/// every iteration (before the drain/step round). It is the sanctioned place
/// to post timed messages: the message queue has no mutex, so only this
/// thread may touch app.queue() — a wall-clock playhead sample throttles
/// inside the hook and posts Timer messages from there.
Status run_x11(App& app, const std::string& title, int width = 640, int height = 400,
               const std::function<void()>& on_tick = nullptr);

}  // namespace gui
}  // namespace oa