#include "oa/gui/button.hpp"

#include "oa/gui/font.hpp"

namespace oa {
namespace gui {

Button::Button(std::string text) : text_(std::move(text)) {}

bool Button::handle_message(const Message& msg) {
  switch (msg.type) {
    case MessageType::MouseDown:
      if (!pressed_ && hit_test(msg.pos)) {
        pressed_ = true;
        hovered_ = true;  // the cursor is inside by definition
        return true;
      }
      return false;  // already pressed (or missed): let others see it
    case MessageType::MouseUp:
      if (pressed_) {
        pressed_ = false;
        // Capture delivers this even when the cursor left the bounds;
        // only a release inside counts as a click. The release point is
        // the freshest cursor position we will see, so re-sync hover here.
        hovered_ = hit_test(msg.pos);
        if (hit_test(msg.pos) && on_click_) on_click_();
        return true;
      }
      return false;
    case MessageType::MouseMove:
      // Enter/refresh while the cursor crosses us. Moves routed elsewhere
      // never arrive (Container routes by hit), so a fast exit leaves a
      // stale hover until the next move here or a captured release — no
      // Enter/Leave messages exist in the protocol to do better.
      hovered_ = hit_test(msg.pos);
      return pressed_;  // swallow moves while pressed
    default:
      return false;
  }
}

void Button::paint(Surface& s) {
  const Rect r = bounds_;
  // Visual states (TASK-288): disabled > pressed > hover > idle. Disabled
  // widgets receive no positional messages (Widget::hit_test gates on
  // enabled_), so hover cannot light up while disabled; reading enabled()
  // live makes a mid-hover set_enabled() repaint correctly.
  Color bg = colors::light_gray;
  Color fg = colors::black;
  if (!enabled()) {
    bg = colors::dark_gray;
    fg = colors::gray;  // muted text on the dark body
  } else if (pressed_) {
    bg = colors::gray;
  } else if (hovered_) {
    bg = colors::white;
  }
  s.fill_rect(r, bg);
  const int tw = font::text_width(text_);
  const Point origin{r.x + (r.width - tw) / 2, r.y + (r.height - font::kCharHeight) / 2};
  font::draw(s, text_, origin, fg);
}

}  // namespace gui
}  // namespace oa