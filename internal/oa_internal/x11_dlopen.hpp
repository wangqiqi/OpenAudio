// Shared internal helper: dlopen/dlsym loader for libX11.
//
// Both X11 backends — gui's run_x11 (modules/gui/src/x11_backend.cpp) and
// highgui's imshow (modules/highgui/src/x11_window.cpp) — load libX11 at
// runtime with the same mechanics: dlopen("libX11.so.6",
// RTLD_NOW | RTLD_LOCAL), dlsym every entry (recording a miss instead of
// failing fast, so one broken symbol doesn't hide the rest), and on any
// missing symbol dlclose the handle so a retry starts clean
// (review-2026-12 S-7). The *symbol sets differ* — gui binds XSync and
// XSetInputFocus, highgui binds XCloseDisplay — so each backend keeps its
// own symbol-table struct and passes its field list to x11_load():
//
//   bool load_x11(X11Lib* lib) {
//     return oa::internal::x11_load(lib, [](auto& ld) {
//       ld.sym(&X11Lib::open_display, "XOpenDisplay");
//       // ... one line per symbol ...
//     });
//   }
//
// Contract for the table struct `Lib`: it must name its dlopen handle
// `handle` (void*). Every listed field is a function pointer whose full
// Xlib prototype the consumer declares in its own struct — x11_load only
// moves the dlsym result through reinterpret_cast into the consumer's own
// type, so per-backend spellings (e.g. lookup_keysym's return type) are
// preserved verbatim.
//
// Internal header — not installed, not part of the public API. Modules
// consume it through a PRIVATE target_include_directories on the repo-root
// `internal/` tree; it must never surface in modules/*/include/oa/**.

#pragma once

#include <dlfcn.h>

#include <type_traits>

namespace oa {
namespace internal {

// dlopen/dlsym session over one consumer's symbol table. `open` performs
// the dlopen; `sym` resolves one entry into its struct member; `finish`
// applies the partial-load cleanup and reports success.
template <class Lib>
class X11Dlopen {
 public:
  explicit X11Dlopen(Lib* lib) : lib_(lib) {}

  bool open() {
    lib_->handle = dlopen("libX11.so.6", RTLD_NOW | RTLD_LOCAL);
    return lib_->handle != nullptr;
  }

  template <class Field>
  void sym(Field Lib::*field, const char* symbol) {
    void* const ptr = dlsym(lib_->handle, symbol);
    if (ptr == nullptr) {
      ok_ = false;
    }
    lib_->*field =
        reinterpret_cast<std::remove_reference_t<decltype(lib_->*field)>>(ptr);
  }

  bool finish() {
    if (!ok_) {
      // Partial load: drop the handle so a retry (DISPLAY may come back, a
      // broken libX11 may be fixed) starts clean instead of leaking one
      // dlopen reference per attempt (review-2026-12 S-7).
      dlclose(lib_->handle);
      lib_->handle = nullptr;
    }
    return ok_;
  }

 private:
  Lib* lib_ = nullptr;
  bool ok_ = true;
};

// Load libX11 into `lib` and run `bind` (a callable taking
// X11Dlopen<Lib>&) to resolve its symbol set. Returns false when the
// library is missing or any listed symbol is absent — the same contract
// both backends had inline.
template <class Lib, class Bind>
inline bool x11_load(Lib* lib, Bind&& bind) {
  X11Dlopen<Lib> ld(lib);
  if (!ld.open()) {
    return false;
  }
  bind(ld);
  return ld.finish();
}

}  // namespace internal
}  // namespace oa