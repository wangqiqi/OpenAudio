#pragma once

#include "widget.hpp"

#include <functional>

namespace oa {
namespace gui {

/// Horizontal slider (seek bars and friends). Clicking the track or
/// dragging the knob sets the value; user-driven changes fire
/// on_change_. Programmatic set_value() stays silent so app state and
/// UI state can sync without feedback loops.
///
/// Geometry (all surface coordinates): the track spans the bounds inset
/// by 2px on each side; the knob (kKnobWidth wide) travels from the
/// track's left edge to track_right - kKnobWidth. Mapping is integer
/// arithmetic — deterministic, no floats.
class Slider : public Widget {
 public:
  Slider(int min_value, int max_value);

  int minimum() const { return min_; }
  int maximum() const { return max_; }
  int value() const { return value_; }

  /// Clamp to [minimum, maximum] and set silently (no on_change_).
  void set_value(int v);

  void set_on_change(std::function<void(int)> cb) { on_change_ = std::move(cb); }

  bool handle_message(const Message& msg) override;
  void paint(Surface& s) override;
  bool captures_mouse() const override { return dragging_; }

 private:
  static constexpr int kKnobWidth = 6;

  int track_left() const { return bounds_.x + 2; }
  int track_right() const { return bounds_.right() - 2; }
  int travel_left() const { return track_left(); }
  int travel_right() const { return track_right() - kKnobWidth; }
  /// Left edge of the knob for the current value.
  int knob_x() const;
  /// Value for a cursor x (clamped to the travel span).
  int value_at(int x) const;

  int min_ = 0;
  int max_ = 100;
  int value_ = 0;
  bool dragging_ = false;
  std::function<void(int)> on_change_;
};

}  // namespace gui
}  // namespace oa