#pragma once

#include "widget.hpp"

#include <functional>
#include <string>
#include <utility>

namespace oa {
namespace gui {

/// Push button with centered text. Fires on_click_ when the mouse is
/// released inside the bounds. While pressed it captures the mouse
/// (captures_mouse), so dragging out and releasing still resets the
/// button — it just doesn't count as a click.
class Button : public Widget {
 public:
  explicit Button(std::string text = {});

  const std::string& text() const { return text_; }
  void set_text(std::string t) { text_ = std::move(t); }

  void set_on_click(std::function<void()> cb) { on_click_ = std::move(cb); }

  bool pressed() const { return pressed_; }

  /// True while the cursor sits on the button (mouse-move driven). Best
  /// effort: without Enter/Leave messages a fast exit only re-syncs at the
  /// next move routed here or at a captured release.
  bool hovered() const { return hovered_; }

  bool handle_message(const Message& msg) override;
  void paint(Surface& s) override;
  bool captures_mouse() const override { return pressed_; }

 private:
  std::string text_;
  std::function<void()> on_click_;
  bool pressed_ = false;
  bool hovered_ = false;
};

}  // namespace gui
}  // namespace oa