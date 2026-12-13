// Unit tests for the oa::gui X11 window backend (SPRINT-11 TASK-001
// skeleton). Headless-safe by design: the live-window test only runs when
// a display is available (the audioio device soft-skip pattern); CI
// without DISPLAY exercises the NotImplemented path instead.
// Style mirrors the other tests: hand-rolled CHECK, no framework.

#include <oa/gui/x11.hpp>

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