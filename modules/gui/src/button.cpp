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
        return true;
      }
      return false;  // already pressed (or missed): let others see it
    case MessageType::MouseUp:
      if (pressed_) {
        pressed_ = false;
        // Capture delivers this even when the cursor left the bounds;
        // only a release inside counts as a click.
        if (hit_test(msg.pos) && on_click_) on_click_();
        return true;
      }
      return false;
    case MessageType::MouseMove:
      return pressed_;  // swallow moves while pressed
    default:
      return false;
  }
}

void Button::paint(Surface& s) {
  const Rect r = bounds_;
  s.fill_rect(r, pressed_ ? colors::gray : colors::light_gray);
  const int tw = font::text_width(text_);
  const Point origin{r.x + (r.width - tw) / 2, r.y + (r.height - font::kCharHeight) / 2};
  font::draw(s, text_, origin, colors::black);
}

}  // namespace gui
}  // namespace oa