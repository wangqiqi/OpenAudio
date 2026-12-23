#pragma once

// Private abstraction of the gui window/event-loop backend (TASK-330).
//
// run_x11 (public, oa/gui/x11.hpp) is the X11 implementation's entry: it
// builds the concrete backend and dispatches through this interface, so a
// future second backend (Wayland, headset, …) becomes a WindowBackend
// implementation without touching callers or the public header. Deliberately
// minimal — one virtual method, no registry, no dynamic backend selection:
// there is exactly one backend today, so the interface is the boundary and
// nothing more.
//
// Internal header — not installed, never referenced from modules/*/include/oa/**.

#include "oa/gui/app.hpp"

#include <oa/core/core.hpp>

#include <functional>
#include <string>

namespace oa {
namespace gui {

/// Abstract window/event-loop backend. Contract mirrors the public
/// gui::run_x11 doc (oa/gui/x11.hpp): open a window for the app's root
/// widget and run the loop until the app quits or the window closes;
/// single-threaded, no threads spawned. `width`/`height` must be positive
/// (InvalidArg otherwise); a backend with no window system available
/// answers NotImplemented.
class WindowBackend {
 public:
  virtual ~WindowBackend() = default;

  virtual Status run(App& app, const std::string& title, int width, int height,
                     const std::function<void()>& on_tick) = 0;
};

}  // namespace gui
}  // namespace oa