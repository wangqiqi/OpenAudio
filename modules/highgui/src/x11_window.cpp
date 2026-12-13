#include "x11_window.hpp"

#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#if defined(__linux__)
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <dlfcn.h>

// Xlib defines `Status` as a macro for its own int typedef; oa::Status must
// keep its meaning in this translation unit.
#undef Status
#endif

namespace oa {
namespace highgui {
namespace internal {

#if defined(__linux__)

namespace {

// Xlib is loaded at runtime: the public API/ABI stays free of X11 headers
// and the default build keeps no link-time dependency, the same pattern
// audioio uses for libasound. Only the Linux backend exists so far; other
// platforms report NotImplemented.
struct X11Lib {
  void* handle = nullptr;
  Display* (*open_display)(const char*) = nullptr;
  int (*close_display)(Display*) = nullptr;
  int (*default_screen)(Display*) = nullptr;
  Window (*root_window)(Display*, int) = nullptr;
  Visual* (*default_visual)(Display*, int) = nullptr;
  int (*default_depth)(Display*, int) = nullptr;
  GC (*default_gc)(Display*, int) = nullptr;
  Window (*create_simple_window)(Display*, Window, int, int, unsigned, unsigned, unsigned,
                                 unsigned long, unsigned long) = nullptr;
  int (*destroy_window)(Display*, Window) = nullptr;
  int (*store_name)(Display*, Window, const char*) = nullptr;
  int (*select_input)(Display*, Window, long) = nullptr;
  int (*map_window)(Display*, Window) = nullptr;
  int (*resize_window)(Display*, Window, unsigned, unsigned) = nullptr;
  int (*flush)(Display*) = nullptr;
  XImage* (*create_image)(Display*, Visual*, unsigned, int, int, char*, unsigned, unsigned,
                          int, int) = nullptr;
  int (*put_image)(Display*, Drawable, GC, XImage*, int, int, int, int, unsigned,
                   unsigned) = nullptr;
  int (*put_pixel)(XImage*, int, int, unsigned long) = nullptr;
  int (*pending)(Display*) = nullptr;
  int (*next_event)(Display*, XEvent*) = nullptr;
  KeySym (*lookup_keysym)(XKeyEvent*, int) = nullptr;
  Atom (*intern_atom)(Display*, const char*, Bool) = nullptr;
  // XSetWMProtocols returns X11's `Status` (an int), not oa::Status — the
  // name collides inside namespace oa, so spell the type out.
  int (*set_wm_protocols)(Display*, Window, Atom*, int) = nullptr;
  // XSetErrorHandler takes only the handler — not a Display* (its real
  // prototype is XErrorHandler XSetErrorHandler(XErrorHandler)); a
  // two-argument declaration here would register the Display pointer as
  // the handler under SysV ABI (review sprint-14 fix-up).
  int (*set_error_handler)(int (*)(Display*, XErrorEvent*)) = nullptr;
  void (*get_error_text)(Display*, int, char*, int) = nullptr;
};

bool load_x11(X11Lib* lib) {
  lib->handle = dlopen("libX11.so.6", RTLD_NOW | RTLD_LOCAL);
  if (lib->handle == nullptr) {
    return false;
  }
  bool ok = true;
#define OA_LOAD(field, symbol)                                   \
  do {                                                           \
    lib->field = reinterpret_cast<decltype(lib->field)>(         \
        dlsym(lib->handle, symbol));                             \
    if (lib->field == nullptr) {                                 \
      ok = false;                                                \
    }                                                            \
  } while (0)
  OA_LOAD(open_display, "XOpenDisplay");
  OA_LOAD(close_display, "XCloseDisplay");
  OA_LOAD(default_screen, "XDefaultScreen");
  OA_LOAD(root_window, "XRootWindow");
  OA_LOAD(default_visual, "XDefaultVisual");
  OA_LOAD(default_depth, "XDefaultDepth");
  OA_LOAD(default_gc, "XDefaultGC");
  OA_LOAD(create_simple_window, "XCreateSimpleWindow");
  OA_LOAD(destroy_window, "XDestroyWindow");
  OA_LOAD(store_name, "XStoreName");
  OA_LOAD(select_input, "XSelectInput");
  OA_LOAD(map_window, "XMapWindow");
  OA_LOAD(resize_window, "XResizeWindow");
  OA_LOAD(flush, "XFlush");
  OA_LOAD(create_image, "XCreateImage");
  OA_LOAD(put_image, "XPutImage");
  OA_LOAD(put_pixel, "XPutPixel");
  OA_LOAD(pending, "XPending");
  OA_LOAD(next_event, "XNextEvent");
  OA_LOAD(lookup_keysym, "XLookupKeysym");
  OA_LOAD(intern_atom, "XInternAtom");
  OA_LOAD(set_wm_protocols, "XSetWMProtocols");
  OA_LOAD(set_error_handler, "XSetErrorHandler");
  OA_LOAD(get_error_text, "XGetErrorText");
#undef OA_LOAD
  if (!ok) {
    // Partial load: drop the handle so a retry (DISPLAY may come back, a
    // broken libX11 may be fixed) starts clean instead of leaking one
    // dlopen reference per attempt (review-2026-12 S-7).
    dlclose(lib->handle);
    lib->handle = nullptr;
  }
  return ok;
}

struct WindowState {
  Window win = 0;
  int width = 0;
  int height = 0;
  std::vector<std::uint8_t> rgb;  // last frame, for Expose redraws
};

struct X11State {
  X11Lib lib;
  bool loaded = false;
  Display* dpy = nullptr;
  int screen = 0;
  Window root = 0;
  GC gc = nullptr;
  Atom wm_delete = 0;
  std::unordered_map<std::string, WindowState> windows;
  std::mutex mu;
};

// Process-lifetime singleton: opening/closing Xlib repeatedly (or closing the
// display from a static destructor) is exactly the teardown class of bug the
// thread pool already paid for. The OS reclaims the display at exit.
X11State& state() {
  static X11State* s = new X11State();
  return *s;
}

// X error handler: print and continue. The libX11 on this platform's
// default handler *terminates the process* when an error is read (observed
// on Xvfb: any BadMatch kills the client) — unacceptable for an imshow
// runtime that must survive transient X errors (focus races, resize
// flicker). Same handler as the gui window backend, mirrored here rather
// than shared (research/decisions/gui-x11-backend.md: no shared code until
// a third consumer). Runs on the thread making X calls, which already
// holds X11State::mu — hence no locking here; state() itself does not lock.
int x11_error_handler(Display* dpy, XErrorEvent* ev) {
  char text[128] = {0};
  X11State& s = state();
  if (s.lib.get_error_text != nullptr) {
    s.lib.get_error_text(dpy, ev->error_code, text, sizeof(text) - 1);
  }
  std::fprintf(stderr, "highgui::x11: X error %d (%s) request %u serial %lu — continuing\n",
               static_cast<int>(ev->error_code), text, static_cast<unsigned>(ev->request_code),
               static_cast<unsigned long>(ev->serial));
  return 0;
}

bool ensure_display(X11State& s) {
  if (s.dpy != nullptr) {
    return true;
  }
  if (!s.loaded) {
    s.loaded = load_x11(&s.lib);
    if (!s.loaded) {
      return false;
    }
  }
  s.dpy = s.lib.open_display(nullptr);  // retried on every call: DISPLAY may come back
  if (s.dpy == nullptr) {
    return false;
  }
  s.lib.set_error_handler(x11_error_handler);
  s.screen = s.lib.default_screen(s.dpy);
  s.root = s.lib.root_window(s.dpy, s.screen);
  s.gc = s.lib.default_gc(s.dpy, s.screen);
  s.wm_delete = s.lib.intern_atom(s.dpy, "WM_DELETE_WINDOW", False);
  return true;
}

unsigned long scaled_component(int value, unsigned long mask) {
  if (mask == 0) {
    return 0;
  }
  int shift = 0;
  while (((mask >> shift) & 1ul) == 0) {
    ++shift;
  }
  const unsigned long max = mask >> shift;
  return (static_cast<unsigned long>(value) * max / 255ul) << shift;
}

void blit(X11State& s, WindowState& w) {
  if (w.win == 0 || w.rgb.empty() || w.width <= 0 || w.height <= 0) {
    return;
  }
  Visual* const visual = s.lib.default_visual(s.dpy, s.screen);
  XImage* const image = s.lib.create_image(s.dpy, visual, s.lib.default_depth(s.dpy, s.screen),
                                           ZPixmap, 0, nullptr, static_cast<unsigned>(w.width),
                                           static_cast<unsigned>(w.height), 32, 0);
  if (image == nullptr) {
    return;
  }
  // XCreateImage allocates no pixel storage when handed a null data pointer
  // in this Xlib; own the buffer here and hand it back before destroying the
  // image so the teardown cannot free memory it does not own.
  std::vector<char> pixels(static_cast<std::size_t>(image->bytes_per_line) *
                           static_cast<std::size_t>(w.height));
  image->data = pixels.data();
  const unsigned long red = visual->red_mask;
  const unsigned long green = visual->green_mask;
  const unsigned long blue = visual->blue_mask;
  for (int y = 0; y < w.height; ++y) {
    for (int x = 0; x < w.width; ++x) {
      const std::size_t o = (static_cast<std::size_t>(y) * w.width + x) * 3;
      const unsigned long pixel = scaled_component(w.rgb[o + 0], red) |
                                  scaled_component(w.rgb[o + 1], green) |
                                  scaled_component(w.rgb[o + 2], blue);
      s.lib.put_pixel(image, x, y, pixel);
    }
  }
  s.lib.put_image(s.dpy, w.win, s.gc, image, 0, 0, 0, 0, static_cast<unsigned>(w.width),
                  static_cast<unsigned>(w.height));
  s.lib.flush(s.dpy);
  image->data = nullptr;
  // XDestroyImage is a macro over image->f.destroy_image: it frees the
  // struct and the data XCreateImage allocated.
  XDestroyImage(image);
}

void erase_window(X11State& s, Window win) {
  for (auto it = s.windows.begin(); it != s.windows.end(); ++it) {
    if (it->second.win == win) {
      s.windows.erase(it);
      return;
    }
  }
}

}  // namespace

bool x11_available() {
  X11State& s = state();
  const std::lock_guard<std::mutex> lock(s.mu);
  return ensure_display(s);
}

oa::Status x11_show(const std::string& name, const Image& image) {
  if (image.empty() || image.channels() < 3) {
    return oa::Status::error(oa::StatusCode::InvalidArg, "highgui::imshow: empty/non-RGB image");
  }
  X11State& s = state();
  const std::lock_guard<std::mutex> lock(s.mu);
  if (!ensure_display(s)) {
    return oa::Status::error(oa::StatusCode::NotImplemented,
                             "highgui::imshow: no window backend (no X display; set DISPLAY)");
  }
  WindowState& w = s.windows[name];
  if (w.win == 0) {
    w.win = s.lib.create_simple_window(s.dpy, s.root, 0, 0, static_cast<unsigned>(image.width()),
                                       static_cast<unsigned>(image.height()), 0, 0, 0);
    if (w.win == 0) {
      return oa::Status::error(oa::StatusCode::BackendError,
                               "highgui::imshow: XCreateSimpleWindow failed");
    }
    s.lib.select_input(s.dpy, w.win, ExposureMask | KeyPressMask | StructureNotifyMask);
    s.lib.store_name(s.dpy, w.win, name.c_str());
    if (s.wm_delete != 0) {
      Atom protocol = s.wm_delete;
      s.lib.set_wm_protocols(s.dpy, w.win, &protocol, 1);
    }
    s.lib.map_window(s.dpy, w.win);
  } else if (w.width != image.width() || w.height != image.height()) {
    s.lib.resize_window(s.dpy, w.win, static_cast<unsigned>(image.width()),
                        static_cast<unsigned>(image.height()));
  }
  w.width = image.width();
  w.height = image.height();
  w.rgb.assign(image.data(), image.data() + static_cast<std::size_t>(image.width()) *
                                                  static_cast<std::size_t>(image.height()) * 3);
  blit(s, w);
  return oa::Status::OK();
}

int x11_wait_key(int delay_ms) {
  X11State& s = state();
  const std::lock_guard<std::mutex> lock(s.mu);
  if (!ensure_display(s)) {
    return -1;
  }
  int key = -1;
  const auto start = std::chrono::steady_clock::now();
  for (;;) {
    while (s.lib.pending(s.dpy) > 0) {
      XEvent event;
      s.lib.next_event(s.dpy, &event);
      if (event.type == Expose) {
        for (auto& entry : s.windows) {
          if (entry.second.win == event.xexpose.window) {
            blit(s, entry.second);
            break;
          }
        }
      } else if (event.type == KeyPress) {
        key = static_cast<int>(s.lib.lookup_keysym(&event.xkey, 0));
      } else if (event.type == ClientMessage) {
        if (static_cast<Atom>(event.xclient.data.l[0]) == s.wm_delete) {
          s.lib.destroy_window(s.dpy, event.xclient.window);
          erase_window(s, event.xclient.window);
        }
      } else if (event.type == DestroyNotify) {
        erase_window(s, event.xdestroywindow.window);
      }
    }
    if (key >= 0) {
      return key;
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - start)
                             .count();
    if (delay_ms > 0 && elapsed >= delay_ms) {
      return -1;
    }
    if (s.windows.empty()) {
      return -1;  // nothing left to wait on
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
}

#else  // not Linux

bool x11_available() { return false; }

oa::Status x11_show(const std::string&, const Image&) {
  return oa::Status::error(oa::StatusCode::NotImplemented,
                           "highgui::imshow: only the X11 (Linux) backend exists so far");
}

int x11_wait_key(int) { return -1; }

#endif

}  // namespace internal
}  // namespace highgui
}  // namespace oa
