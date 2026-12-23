#include "oa/gui/x11.hpp"

#include "oa/gui/surface.hpp"
#include "window_backend.hpp"   // private WindowBackend interface (TASK-330)
#include "x11_keysym_map.hpp"  // private pure mappings (no X11 headers)

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

#if defined(__linux__) && OA_GUI_X11_HEADERS
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <oa_internal/x11_dlopen.hpp>  // shared dlopen/dlsym mechanics

// Xlib defines `Status` as a macro for its own int typedef; oa::Status must
// keep its meaning in this translation unit (same trick as highgui).
#undef Status
#endif

namespace oa {
namespace gui {

#if defined(__linux__) && OA_GUI_X11_HEADERS

namespace {

// Xlib is loaded at runtime: the public API/ABI stays free of X11 headers
// and the default build keeps no link-time dependency — the same pattern
// highgui (libX11) and audioio (libasound) use. Only the Linux backend
// exists so far; other platforms report NotImplemented.
struct X11Lib {
  void* handle = nullptr;
  Display* (*open_display)(const char*) = nullptr;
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
  int (*sync)(Display*, Bool) = nullptr;
  XImage* (*create_image)(Display*, Visual*, unsigned, int, int, char*, unsigned, unsigned,
                          int, int) = nullptr;
  int (*put_image)(Display*, Drawable, GC, XImage*, int, int, int, int, unsigned,
                   unsigned) = nullptr;
  int (*put_pixel)(XImage*, int, int, unsigned long) = nullptr;
  int (*pending)(Display*) = nullptr;
  int (*next_event)(Display*, XEvent*) = nullptr;
  unsigned long (*lookup_keysym)(XKeyEvent*, int) = nullptr;
  int (*set_input_focus)(Display*, Window, int, unsigned long) = nullptr;
  // XSetErrorHandler takes only the handler — not a Display* (real
  // prototype: XErrorHandler XSetErrorHandler(XErrorHandler)); the
  // previous two-argument form passed the Display* in the handler
  // register position under SysV ABI (fix-up alongside highgui).
  int (*set_error_handler)(int (*)(Display*, XErrorEvent*)) = nullptr;
  void (*get_error_text)(Display*, int, char*, int) = nullptr;
  Atom (*intern_atom)(Display*, const char*, Bool) = nullptr;
  // XSetWMProtocols returns X11's `Status` (an int), not oa::Status — the
  // name collides inside namespace oa, so spell the type out.
  int (*set_wm_protocols)(Display*, Window, Atom*, int) = nullptr;
};

// Symbol set and load mechanics live in the shared loader
// (internal/oa_internal/x11_dlopen.hpp); this list keeps gui's exact
// symbols — including its XSync/XSetInputFocus entries, which highgui does
// not bind.
bool load_x11(X11Lib* lib) {
  return oa::internal::x11_load(lib, [](oa::internal::X11Dlopen<X11Lib>& ld) {
    ld.sym(&X11Lib::open_display, "XOpenDisplay");
    ld.sym(&X11Lib::default_screen, "XDefaultScreen");
    ld.sym(&X11Lib::root_window, "XRootWindow");
    ld.sym(&X11Lib::default_visual, "XDefaultVisual");
    ld.sym(&X11Lib::default_depth, "XDefaultDepth");
    ld.sym(&X11Lib::default_gc, "XDefaultGC");
    ld.sym(&X11Lib::create_simple_window, "XCreateSimpleWindow");
    ld.sym(&X11Lib::destroy_window, "XDestroyWindow");
    ld.sym(&X11Lib::store_name, "XStoreName");
    ld.sym(&X11Lib::select_input, "XSelectInput");
    ld.sym(&X11Lib::map_window, "XMapWindow");
    ld.sym(&X11Lib::resize_window, "XResizeWindow");
    ld.sym(&X11Lib::flush, "XFlush");
    ld.sym(&X11Lib::sync, "XSync");
    ld.sym(&X11Lib::create_image, "XCreateImage");
    ld.sym(&X11Lib::put_image, "XPutImage");
    ld.sym(&X11Lib::put_pixel, "XPutPixel");
    ld.sym(&X11Lib::pending, "XPending");
    ld.sym(&X11Lib::next_event, "XNextEvent");
    ld.sym(&X11Lib::lookup_keysym, "XLookupKeysym");
    ld.sym(&X11Lib::set_input_focus, "XSetInputFocus");
    ld.sym(&X11Lib::set_error_handler, "XSetErrorHandler");
    ld.sym(&X11Lib::get_error_text, "XGetErrorText");
    ld.sym(&X11Lib::intern_atom, "XInternAtom");
    ld.sym(&X11Lib::set_wm_protocols, "XSetWMProtocols");
  });
}

// Event mask the window listens for: painting (Expose), geometry
// (StructureNotify → resize), and the input pump (buttons, motion, keys).
constexpr long kInputMask = ExposureMask | StructureNotifyMask | ButtonPressMask |
                             ButtonReleaseMask | PointerMotionMask | KeyPressMask;

struct WindowState {
  Window win = 0;
  int width = 0;
  int height = 0;
  bool want_focus = false;  // set on map; consumed by the first Expose
  std::vector<std::uint8_t> rgba;  // last frame, for Expose redraws
};

struct X11State {
  X11Lib lib;
  bool loaded = false;
  Display* dpy = nullptr;
  int screen = 0;
  Window root = 0;
  GC gc = nullptr;
  Atom wm_delete = 0;
  WindowState win;  // one window per process: a gui app is single-window
  std::mutex mu;
};

// Process-lifetime singleton: opening/closing Xlib repeatedly (or closing
// the display from a static destructor) is exactly the teardown class of
// bug the thread pool already paid for. The OS reclaims the display at
// exit (same policy as highgui's backend).
X11State& state() {
  static X11State* s = new X11State();
  return *s;
}

// X error handler: print and continue. The libX11 on this platform's
// default handler *terminates the process* when an error is read (observed
// on Xvfb: any BadMatch kills the client) — unacceptable for a GUI runtime
// that must survive transient X errors (focus races, resize flicker).
// Runs on the thread making X calls, which already holds X11State::mu —
// hence no locking here; state() itself does not lock.
int x11_error_handler(Display* dpy, XErrorEvent* ev) {
  char text[128] = {0};
  X11State& s = state();
  if (s.lib.get_error_text != nullptr) {
    s.lib.get_error_text(dpy, ev->error_code, text, sizeof(text) - 1);
  }
  std::fprintf(stderr, "gui::x11: X error %d (%s) request %u serial %lu — continuing\n",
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

// 8-bit channel -> visual channel of the given mask, the highgui blit's
// scaling trick (TrueColor visuals place the channels at different bits).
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

// Push one RGBA8 frame to the window and remember it for Expose redraws.
void blit_frame(X11State& s, WindowState& w, const std::uint8_t* rgba, int width, int height) {
  if (w.win == 0 || rgba == nullptr || width <= 0 || height <= 0) {
    return;
  }
  w.rgba.assign(rgba, rgba + static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
  w.width = width;
  w.height = height;
  Visual* const visual = s.lib.default_visual(s.dpy, s.screen);
  XImage* const image =
      s.lib.create_image(s.dpy, visual, s.lib.default_depth(s.dpy, s.screen), ZPixmap, 0, nullptr,
                         static_cast<unsigned>(width), static_cast<unsigned>(height), 32, 0);
  if (image == nullptr) {
    return;
  }
  // XCreateImage allocates no pixel storage when handed a null data pointer
  // in this Xlib; own the buffer here and hand it back before destroying the
  // image so the teardown cannot free memory it does not own (highgui's fix,
  // kept verbatim).
  std::vector<char> pixels(static_cast<std::size_t>(image->bytes_per_line) *
                           static_cast<std::size_t>(height));
  image->data = pixels.data();
  const unsigned long red = visual->red_mask;
  const unsigned long green = visual->green_mask;
  const unsigned long blue = visual->blue_mask;
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      const std::size_t o = (static_cast<std::size_t>(y) * width + x) * 4;
      const unsigned long pixel =
          scaled_component(rgba[o + 0], red) | scaled_component(rgba[o + 1], green) |
          scaled_component(rgba[o + 2], blue);
      s.lib.put_pixel(image, x, y, pixel);
    }
  }
  s.lib.put_image(s.dpy, w.win, s.gc, image, 0, 0, 0, 0, static_cast<unsigned>(width),
                  static_cast<unsigned>(height));
  s.lib.flush(s.dpy);
  image->data = nullptr;
  // XDestroyImage is a macro over image->f.destroy_image: it frees the
  // struct and the data XCreateImage allocated.
  XDestroyImage(image);
}

/// Window-backed surface: widgets paint into an internal RGBA8 buffer, the
/// backend blits it to the X window. Drawing honors the Surface clip stack
/// directly (a nested RasterSurface would carry its own, empty, clip stack).
class X11Surface final : public Surface {
 public:
  X11Surface(int width, int height)
      : width_(std::max(0, width)), height_(std::max(0, height)) {
    px_.resize(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_) * 4, 0);
  }

  int width() const override { return width_; }
  int height() const override { return height_; }

  void fill(Color c) override {
    const Rect cl = clip();
    for (int y = cl.y; y < cl.bottom(); ++y) {
      for (int x = cl.x; x < cl.right(); ++x) put(x, y, c);
    }
  }

  void fill_rect(const Rect& r, Color c) override {
    const Rect cl = r.intersection(clip());
    for (int y = cl.y; y < cl.bottom(); ++y) {
      for (int x = cl.x; x < cl.right(); ++x) put(x, y, c);
    }
  }

  void set_pixel(Point p, Color c) override {
    if (!clip().contains(p)) return;
    put(p.x, p.y, c);
  }

  /// New backing size (window resize). Contents are dropped; the next
  /// repaint fills them.
  void resize(int width, int height) {
    width_ = std::max(0, width);
    height_ = std::max(0, height);
    px_.assign(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_) * 4, 0);
  }

  const std::uint8_t* rgba() const { return px_.data(); }

 private:
  void put(int x, int y, Color c) {
    std::uint8_t* p = &px_[(static_cast<std::size_t>(y) * width_ + x) * 4];
    p[0] = c.r;
    p[1] = c.g;
    p[2] = c.b;
    p[3] = c.a;
  }

  int width_ = 0;
  int height_ = 0;
  std::vector<std::uint8_t> px_;
};

}  // namespace

bool x11_available() {
  X11State& s = state();
  const std::lock_guard<std::mutex> lock(s.mu);
  return ensure_display(s);
}

// X11 implementation of the private WindowBackend interface: the run/event
// loop lives here, behind the interface boundary (window_backend.hpp), so a
// future second backend slots in without touching callers.
class X11Backend final : public WindowBackend {
 public:
  Status run(App& app, const std::string& title, int width, int height,
             const std::function<void()>& on_tick) override {
    if (width <= 0 || height <= 0) {
      return Status::error(StatusCode::InvalidArg, "gui::run_x11: window size must be positive");
    }
    X11State& s = state();
    const std::lock_guard<std::mutex> lock(s.mu);
    if (!ensure_display(s)) {
      return Status::error(StatusCode::NotImplemented,
                           "gui::run_x11: no window backend (no X display; set DISPLAY)");
    }

    WindowState& w = s.win;
    if (w.win != 0) {  // fresh window per run; retire any previous one
      s.lib.destroy_window(s.dpy, w.win);
      w = WindowState{};
    }
    w.win = s.lib.create_simple_window(s.dpy, s.root, 0, 0, static_cast<unsigned>(width),
                                       static_cast<unsigned>(height), 0, 0, 0);
    if (w.win == 0) {
      return Status::error(StatusCode::BackendError, "gui::run_x11: XCreateSimpleWindow failed");
    }
    s.lib.select_input(s.dpy, w.win, kInputMask);
    s.lib.store_name(s.dpy, w.win, title.c_str());
    if (s.wm_delete != 0) {
      Atom protocol = s.wm_delete;
      s.lib.set_wm_protocols(s.dpy, w.win, &protocol, 1);
    }
    s.lib.map_window(s.dpy, w.win);
    // Keyboard focus is taken on the first Expose, not here: mapping is
    // asynchronous, so the window is not yet viewable at this point (an
    // immediate XSetInputFocus fails BadMatch). With a window manager present
    // it would set focus on map anyway; on a bare Xvfb this is the only way
    // KeyPress events reach the window at all.
    w.want_focus = true;
    w.width = width;
    w.height = height;

    X11Surface surf(width, height);
    bool first = true;
    for (;;) {
      // Per-iteration hook on the loop thread: the only sanctioned place
      // outside dispatch to post timed messages (queue has no mutex).
      if (on_tick) on_tick();
      bool expose = false;
      bool resized = false;
      while (s.lib.pending(s.dpy) > 0) {
        XEvent event;
        s.lib.next_event(s.dpy, &event);
        if (event.type == Expose) {
          expose = true;
          if (w.want_focus && s.lib.set_input_focus != nullptr) {
            s.lib.set_input_focus(s.dpy, w.win, 2 /* RevertToParent */, 0 /* CurrentTime */);
            w.want_focus = false;
          }
        } else if (event.type == ConfigureNotify) {
          const int cw = event.xconfigure.width;
          const int ch = event.xconfigure.height;
          if (cw > 0 && ch > 0 && (cw != surf.width() || ch != surf.height())) {
            surf.resize(cw, ch);
            resized = true;
          }
        } else if (event.type == ClientMessage) {
          if (static_cast<Atom>(event.xclient.data.l[0]) == s.wm_delete) {
            // A quit guard (e.g. unsaved-changes in the annotator) defers the
            // first close; it flags the UI itself, so the second close — or a
            // quit after saving — goes through.
            if (!app.quit_blocked()) {
              app.request_quit();
            }
          }
        } else if (event.type == DestroyNotify &&
                   static_cast<Window>(event.xdestroywindow.window) == w.win) {
          // This window was destroyed externally — some window managers close
          // without delivering WM_DELETE (observed: _NET_CLOSE_WINDOW handled
          // as a raw destroy). Without this the loop kept blitting the dead
          // window: an endless BadDrawable stream under the tick hook, never
          // quitting (exposed once the error handler was actually installed).
          // Matched on the XID: stale destroy notifications from a previous
          // run_x11 window (Xlib reuses IDs) must not kill this round.
          app.request_quit();
        } else if (event.type == ButtonPress || event.type == ButtonRelease) {
          const int b = x11_detail::x11_button_to_gui(static_cast<int>(event.xbutton.button));
          if (b >= 0) {  // wheel buttons (4/5) drop: no scroll consumer yet
            Message m;
            m.type = event.type == ButtonPress ? MessageType::MouseDown : MessageType::MouseUp;
            m.pos = Point{event.xbutton.x, event.xbutton.y};
            m.button = b;
            app.queue().post(m);
          }
        } else if (event.type == MotionNotify) {
          Message m;
          m.type = MessageType::MouseMove;
          m.pos = Point{event.xmotion.x, event.xmotion.y};
          app.queue().post(m);
        } else if (event.type == KeyPress) {
          // Shift-aware keysym pick: column 0 is the unshifted glyph, column
          // 1 the shifted one ('?' lives there on US layouts). XLookupKeysym
          // ignores the event's state, so without this Shift+/ reached apps
          // as '/'. The gap never showed before TASK-244: every key the
          // editor binds (Tab/1-9/Del/Space/Ctrl+letters) is unshifted.
          unsigned long keysym = s.lib.lookup_keysym(&event.xkey, 0);
          if (event.xkey.state & ShiftMask) {
            const unsigned long shifted = s.lib.lookup_keysym(&event.xkey, 1);
            if (shifted != NoSymbol) keysym = shifted;
          }
          const bool ctrl = (event.xkey.state & ControlMask) != 0;
          const int ascii = x11_detail::keysym_to_ascii(keysym, ctrl);
          if (ascii != 0) {
            Message m;
            m.type = MessageType::KeyDown;
            m.key = ascii;
            app.queue().post(m);
          }
        }
        // Anything else (focus changes, etc.) is ignored: the app repaints
        // every step regardless.
      }

      // One dispatch round + one repaint. step() always repaints, so the
      // surface is fresh; the blit is what costs, so gate it on change.
      const int dispatched = app.step(surf);
      if (expose || first || resized || dispatched > 0) {
        blit_frame(s, w, surf.rgba(), surf.width(), surf.height());
      }
      first = false;

      if (app.quit_requested()) {
        break;
      }
      // Busy while messages flow, idle-poll otherwise.
      std::this_thread::sleep_for(std::chrono::milliseconds(dispatched > 0 ? 1 : 10));
    }

    s.lib.destroy_window(s.dpy, w.win);
    // Drain in-flight events for the destroyed window before returning:
    // destroy is asynchronous, and a stale DestroyNotify arriving during the
    // next run_x11 call (Xlib reuses window IDs) would otherwise look like an
    // external kill of the new window.
    s.lib.sync(s.dpy, False);
    w = WindowState{};
    return Status::OK();
  }
};

Status run_x11(App& app, const std::string& title, int width, int height,
               const std::function<void()>& on_tick) {
  X11Backend backend;
  return backend.run(app, title, width, height, on_tick);
}

#else  // not Linux, or no complete X11 headers at build time

bool x11_available() { return false; }

// Same WindowBackend shape as the Linux branch: run_x11 dispatches through
// the interface everywhere, so this stub stays drop-in replaceable by the
// real implementation. Signatures mirror x11.hpp (including on_tick): this
// TU compiles on the primary platform with the Linux branch live, so a drift
// here only breaks the link on other platforms — exactly what happened
// before it was caught (review-2026-12 S-6).
class X11Backend final : public WindowBackend {
 public:
  Status run(App&, const std::string&, int width, int height,
             const std::function<void()>& /*on_tick*/) override {
    if (width <= 0 || height <= 0) {
      return Status::error(StatusCode::InvalidArg, "gui::run_x11: window size must be positive");
    }
    return Status::error(StatusCode::NotImplemented,
                         "gui::run_x11: no X11 backend (non-Linux host, or built "
                         "without complete X11 headers)");
  }
};

Status run_x11(App& app, const std::string& title, int width, int height,
               const std::function<void()>& on_tick) {
  X11Backend backend;
  return backend.run(app, title, width, height, on_tick);
}

#endif

}  // namespace gui
}  // namespace oa