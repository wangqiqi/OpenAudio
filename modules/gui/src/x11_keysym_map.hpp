#pragma once

// Private helper for the X11 backend (SPRINT-11 TASK-002): the keysym →
// key-code and button-number mappings are **pure integer functions** — no
// X11 headers, no display — so they unit-test on any host (including the
// header-less stub build). The keysym values below are the ABI-stable
// constants from X11/keysymdef.h (hardcoded on purpose: this header must
// compile without X11).
//
// Not installed, not part of the public ABI: only x11_backend.cpp and its
// unit test include it.

namespace oa {
namespace gui {
namespace x11_detail {

// X keysyms for the control keys the editor consumes (keys:: constants in
// annotation_editor.hpp are ASCII by contract).
constexpr unsigned long kXKBackSpace = 0xff08ul;
constexpr unsigned long kXKTab = 0xff09ul;
constexpr unsigned long kXKReturn = 0xff0dul;
constexpr unsigned long kXKEscape = 0x1bul;
constexpr unsigned long kXKKPEnter = 0xff8dul;
constexpr unsigned long kXKDelete = 0xfffful;

/// Keysym → platform-neutral key code (ASCII), or 0 when unmapped.
/// Latin-1 keysyms for printable ASCII (0x20–0x7e: letters, digits, space,
/// punctuation) map directly; the control keys above need the special
/// cases because their keysyms live in the 0xff00+ function-key range.
///
/// `ctrl` (the X Control mask seen on the KeyPress) folds Ctrl+letter onto
/// the terminal-convention C0 codes (letter-'A'+1), so Ctrl+Z arrives as
/// 26 / Ctrl+Y as 25 and the editor can consume them without the backend
/// knowing the app's key contract. Both cases are accepted (Ctrl+Shift+Z
/// shows up as 'Z' with the mask set). Non-letter keysyms ignore `ctrl`.
inline int keysym_to_ascii(unsigned long keysym, bool ctrl = false) {
  switch (keysym) {
    case kXKBackSpace:
      return 8;
    case kXKTab:
      return 9;
    case kXKReturn:
    case kXKKPEnter:
      return 13;
    case kXKEscape:
      return 27;
    case kXKDelete:
      return 127;
    default:
      break;
  }
  if (ctrl && ((keysym >= 'a' && keysym <= 'z') ||
               (keysym >= 'A' && keysym <= 'Z'))) {
    const unsigned long upper = (keysym >= 'a') ? keysym - 32ul : keysym;
    return static_cast<int>(upper - 'A' + 1ul);
  }
  if (keysym >= 0x20ul && keysym <= 0x7eul) {
    return static_cast<int>(keysym);
  }
  return 0;  // function keys, modifiers, unmapped keycodes: ignored
}

/// X button number → gui button number (Message::button, 0 = left).
/// X: 1 = left, 2 = middle, 3 = right. Wheel buttons (4/5) are out of
/// scope for this sprint: they map to -1 and the pump drops them.
inline int x11_button_to_gui(int button) {
  switch (button) {
    case 1:
      return 0;
    case 2:
      return 1;
    case 3:
      return 2;
    default:
      return -1;
  }
}

}  // namespace x11_detail
}  // namespace gui
}  // namespace oa