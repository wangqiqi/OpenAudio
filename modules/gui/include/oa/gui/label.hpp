#pragma once

#include "font.hpp"
#include "widget.hpp"

#include <string>
#include <utility>

namespace oa {
namespace gui {

/// Static text rendered with the built-in 5x7 font (see font.hpp).
/// Text starts at the widget's top-left corner; overflow is clipped by
/// the paint_tree clip, not wrapped.
class Label : public Widget {
 public:
  explicit Label(std::string text = {}) : text_(std::move(text)) {}

  const std::string& text() const { return text_; }
  void set_text(std::string t) { text_ = std::move(t); }

  void set_text_color(Color c) { color_ = c; }
  Color text_color() const { return color_; }

  void paint(Surface& s) override {
    font::draw(s, text_, Point{bounds_.x, bounds_.y}, color_);
  }

 private:
  std::string text_;
  Color color_ = colors::black;
};

}  // namespace gui
}  // namespace oa