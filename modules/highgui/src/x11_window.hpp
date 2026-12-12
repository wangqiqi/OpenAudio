#pragma once

// Private X11 window backend for highgui::imshow / waitKey. Not part of the
// public API: Xlib is loaded with dlopen and never appears in oa/** headers.

#include <oa/core/core.hpp>

#include <string>

namespace oa {
namespace highgui {
namespace internal {

/// True when an X display can be opened (Linux + DISPLAY); headless is false.
bool x11_available();

/// Opens/reuses the window `name` and draws `image` into it.
Status x11_show(const std::string& name, const Image& image);

/// Pumps X events for `delay_ms` (<= 0 blocks until a key or close) and
/// returns the keysym, or -1 when nothing was pressed.
int x11_wait_key(int delay_ms);

}  // namespace internal
}  // namespace highgui
}  // namespace oa
