#include "oa/gui/slider.hpp"

#include <algorithm>

namespace oa {
namespace gui {

Slider::Slider(int min_value, int max_value)
    : min_(min_value), max_(max_value), value_(min_value) {}

void Slider::set_value(int v) { value_ = std::clamp(v, min_, max_); }

int Slider::knob_x() const {
  const int lo = travel_left();
  const int hi = travel_right();
  if (hi <= lo || max_ <= min_) return lo;
  return lo + (value_ - min_) * (hi - lo) / (max_ - min_);
}

int Slider::value_at(int x) const {
  const int lo = travel_left();
  const int hi = travel_right();
  if (hi <= lo || max_ <= min_) return min_;
  const int span = hi - lo;
  const int t = std::clamp(x - lo, 0, span);
  return min_ + (t * (max_ - min_)) / span;
}

bool Slider::handle_message(const Message& msg) {
  auto apply = [&](int x) {
    const int v = value_at(x);
    if (v == value_) return;
    value_ = v;
    if (on_change_) on_change_(value_);
  };
  switch (msg.type) {
    case MessageType::MouseDown:
      if (hit_test(msg.pos)) {
        dragging_ = true;
        apply(msg.pos.x);
        return true;
      }
      return false;
    case MessageType::MouseMove:
      if (dragging_) {
        apply(msg.pos.x);
        return true;
      }
      return false;
    case MessageType::MouseUp:
      if (dragging_) {
        dragging_ = false;
        return true;
      }
      return false;
    default:
      return false;
  }
}

void Slider::paint(Surface& s) {
  const Rect r = bounds_;
  const int cy = r.y + r.height / 2;
  const int track_h = r.height >= 2 ? 2 : r.height;
  // Track.
  s.fill_rect(Rect{track_left(), cy - (track_h > 0 ? track_h / 2 : 0),
                   track_right() - track_left(), track_h},
              colors::light_gray);
  // Filled portion (only when the value is above the minimum).
  if (value_ > min_ && track_h > 0) {
    const int fill_right = knob_x() + kKnobWidth / 2;
    if (fill_right > track_left()) {
      s.fill_rect(Rect{track_left(), cy - (track_h / 2), fill_right - track_left(), track_h},
                  colors::blue);
    }
  }
  // Knob.
  const int knob_h = r.height > 4 ? r.height - 4 : r.height;
  const int knob_y = r.y + (r.height - knob_h) / 2;
  s.fill_rect(Rect{knob_x(), knob_y, kKnobWidth, knob_h}, colors::dark_gray);
}

}  // namespace gui
}  // namespace oa