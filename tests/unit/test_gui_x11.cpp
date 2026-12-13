// Unit tests for the oa::gui X11 window backend (SPRINT-11). Headless-safe
// by design: the live-window test only runs when a display is available (the
// audioio device soft-skip pattern); CI without DISPLAY exercises the
// NotImplemented path instead. The keysym/button mappings are pure integer
// functions (private header, no X11), so they test everywhere — including
// the stub build. Style mirrors the other tests: hand-rolled CHECK, no
// framework.

#include <oa/gui/annotation_editor.hpp>
#include <oa/gui/x11.hpp>

#include "../../modules/gui/src/x11_keysym_map.hpp"

#include <iostream>
#include <memory>

static int g_failures = 0;

// Variadic so conditions may contain braced-init commas (Rect{4, 4, 32, 24} & co).
#define CHECK(...)                                                                                  \
  do {                                                                                              \
    if (!(__VA_ARGS__)) {                                                                           \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #__VA_ARGS__ << std::endl;     \
      ++g_failures;                                                                                 \
    }                                                                                               \
  } while (0)

namespace colors = oa::gui::colors;
namespace km = oa::gui::x11_detail;
namespace keys = oa::gui::keys;

namespace {

// Minimal root widget: paints a known pattern so a blit has something real
// to push, and consumes nothing.
class PaintRoot final : public oa::gui::Widget {
 public:
  void paint(oa::gui::Surface& s) override {
    s.fill(colors::dark_gray);
    s.fill_rect(oa::gui::Rect{4, 4, 32, 24}, colors::green);
    s.fill_rect(oa::gui::Rect{12, 10, 8, 8}, colors::red);
  }
};

std::unique_ptr<oa::gui::App> make_app() {
  return std::make_unique<oa::gui::App>(std::make_unique<PaintRoot>());
}

}  // namespace

int main() {
  // Pure mappings first (TASK-002): no display needed, runs on every host.
  {
    // Control keys must land exactly on the editor's ASCII key contract.
    CHECK(km::keysym_to_ascii(km::kXKBackSpace) == keys::kBackspace);
    CHECK(km::keysym_to_ascii(km::kXKTab) == keys::kTab);
    CHECK(km::keysym_to_ascii(km::kXKReturn) == keys::kEnter);
    CHECK(km::keysym_to_ascii(km::kXKKPEnter) == keys::kEnter);
    CHECK(km::keysym_to_ascii(km::kXKEscape) == keys::kEscape);
    CHECK(km::keysym_to_ascii(km::kXKDelete) == keys::kDelete);
    // Latin-1 printables map straight through (space, digits, letters, punct).
    CHECK(km::keysym_to_ascii(0x20ul) == keys::kSpace);
    for (char c = '0'; c <= '9'; ++c) {
      CHECK(km::keysym_to_ascii(static_cast<unsigned long>(c)) == static_cast<int>(c));
    }
    CHECK(km::keysym_to_ascii('a') == 97);
    CHECK(km::keysym_to_ascii('A') == 65);
    CHECK(km::keysym_to_ascii('!') == 33);
    CHECK(km::keysym_to_ascii('~') == 126);
    // Unmapped: function keys, NoSymbol, nonsense → 0 (the pump drops these).
    CHECK(km::keysym_to_ascii(0) == 0);
    CHECK(km::keysym_to_ascii(0xffbeul) == 0);  // F1
    CHECK(km::keysym_to_ascii(0xffe3ul) == 0);  // Shift_L modifier
    CHECK(km::keysym_to_ascii(0xdeadbeeful) == 0);
    // Ctrl+letter → C0 codes (terminal convention letter-'A'+1); both cases
    // accepted (Ctrl+Shift+Z arrives as 'Z' + mask). Non-letters ignore ctrl.
    CHECK(km::keysym_to_ascii('z', true) == keys::kCtrlZ);
    CHECK(km::keysym_to_ascii('Z', true) == keys::kCtrlZ);
    CHECK(km::keysym_to_ascii('y', true) == keys::kCtrlY);
    CHECK(km::keysym_to_ascii('a', true) == 1);
    CHECK(km::keysym_to_ascii('z', false) == 'z');
    CHECK(km::keysym_to_ascii('0', true) == '0');
    CHECK(km::keysym_to_ascii(km::kXKTab, true) == keys::kTab);
    // Button numbers: X 1/2/3 → gui 0/1/2; wheel drops.
    CHECK(km::x11_button_to_gui(1) == 0);
    CHECK(km::x11_button_to_gui(2) == 1);
    CHECK(km::x11_button_to_gui(3) == 2);
    CHECK(km::x11_button_to_gui(4) == -1);
    CHECK(km::x11_button_to_gui(5) == -1);
    std::cout << "  keysym/button mapping OK\n";
  }

  // Size validation comes before any display access.
  {
    auto app = make_app();
    const oa::Status st = oa::gui::run_x11(*app, "t", 0, 100);
    CHECK(!st.ok());
    CHECK(st.code() == oa::StatusCode::InvalidArg);
  }

  const bool avail = oa::gui::x11_available();
  std::cout << "x11_available: " << (avail ? "true" : "false") << "\n";

  if (avail) {
    // Live window round: a pre-posted Quit makes run_x11 run exactly one
    // loop iteration — window create, map, paint, blit, destroy — with no
    // threads and no synthetic input needed.
    auto app = make_app();
    app->queue().post(oa::gui::Message{oa::gui::MessageType::Quit});
    const oa::Status st = oa::gui::run_x11(*app, "OpenAudio gui_x11 test", 320, 200);
    CHECK(st.ok());
    CHECK(app->quit_requested());
    std::cout << "  live window round OK\n";

    // Tick-hook round: the hook fires on the loop thread every iteration and
    // may post to the queue safely; quitting from the hook proves both the
    // hook cadence and the sanctioned cross-message path.
    auto app2 = make_app();
    int ticks = 0;
    const oa::Status st2 =
        oa::gui::run_x11(*app2, "OpenAudio gui_x11 test tick", 320, 200, [&] {
          if (++ticks == 3) {
            app2->queue().post(oa::gui::Message{oa::gui::MessageType::Quit});
          }
        });
    CHECK(st2.ok());
    CHECK(ticks >= 3 && ticks <= 4);
    CHECK(app2->quit_requested());
    std::cout << "  tick-hook round OK (" << ticks << " ticks)\n";
  } else {
    // Headless: must fail cleanly, never crash.
    auto app = make_app();
    const oa::Status st = oa::gui::run_x11(*app, "OpenAudio gui_x11 test", 320, 200);
    CHECK(!st.ok());
    CHECK(st.code() == oa::StatusCode::NotImplemented);
    std::cout << "  headless NotImplemented OK\n";
  }

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_gui_x11 OK\n";
  return 0;
}