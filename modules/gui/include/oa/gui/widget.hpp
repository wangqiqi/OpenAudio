#pragma once

#include "message.hpp"
#include "surface.hpp"
#include "types.hpp"

#include <cstddef>
#include <memory>
#include <vector>

namespace oa {
namespace gui {

/// Base of every UI element. A widget owns its geometry (absolute surface
/// coordinates), its visible/enabled state, and a non-owning back pointer
/// to its parent. Containers own children; a plain Widget never does.
///
/// Events arrive through handle_message() (the app pumps a MessageQueue —
/// GuiLite's message-driven split); painting arrives through paint_tree()
/// against a Surface. No exceptions anywhere: library code never throws.
class Widget {
 public:
  virtual ~Widget();

  // --- geometry (absolute surface coordinates) ---

  const Rect& bounds() const { return bounds_; }
  /// Virtual so layout containers (StackContainer) can re-divide children
  /// whenever their own bounds change.
  virtual void set_bounds(const Rect& r) { bounds_ = r; }
  virtual void move_by(const Point& d) {
    bounds_.x += d.x;
    bounds_.y += d.y;
  }

  // --- state ---

  bool visible() const { return visible_; }
  void set_visible(bool v) { visible_ = v; }
  bool enabled() const { return enabled_; }
  void set_enabled(bool e) { enabled_ = e; }

  /// True when this widget would receive events at p (in bounds, visible
  /// and enabled). Invisible / disabled widgets let events pass through.
  virtual bool hit_test(Point p) const;

  /// Handle one message; return true when consumed. Default: not consumed.
  /// Mouse/key messages are routed by position (see Container); other
  /// kinds reach the widget directly.
  virtual bool handle_message(const Message& msg);

  /// True while this widget wants every mouse message routed to it
  /// regardless of cursor position — a pressed Button, a dragged Slider.
  /// Without this, releasing the mouse outside the widget would never
  /// reach it and it would stay stuck in the pressed state.
  virtual bool captures_mouse() const { return false; }

  /// Topmost capturing widget anywhere in this subtree (self excluded;
  /// reverse add order, nested containers searched recursively).
  /// Containers override; leaf widgets have nothing to search.
  virtual Widget* find_capturing_widget() { return nullptr; }

  /// Draw this widget into s. paint_tree() has already clipped s to
  /// bounds(); implementations draw within bounds() in surface
  /// coordinates.
  virtual void paint(Surface& s) = 0;

  /// Repaint this widget and its subtree: skip when invisible, clip s to
  /// bounds, paint, then descendants in add order (last = topmost).
  void paint_tree(Surface& s);

  /// Non-owning parent, set by Container::add; nullptr at the root.
  Widget* parent() const { return parent_; }

 protected:
  Widget() = default;

  /// Paint descendants (no-op for leaf widgets; Container overrides).
  virtual void paint_children(Surface& s);

  Rect bounds_{};
  bool visible_ = true;
  bool enabled_ = true;
  Widget* parent_ = nullptr;

  // Container::add wires up parent pointers; protected members are not
  // reachable through a base-class pointer otherwise.
  friend class Container;
};

/// A widget that owns children and routes messages to them (topmost
/// first). Paint order is add order, so the last added child is on top.
class Container : public Widget {
 public:
  Container();
  ~Container() override;

  Container(const Container&) = delete;
  Container& operator=(const Container&) = delete;

  /// Takes ownership of w; returns a raw pointer for the caller to keep
  /// using. Returns nullptr for a null widget. Virtual so layout
  /// containers can re-run their layout after every add.
  virtual Widget* add(std::unique_ptr<Widget> w);

  std::size_t child_count() const { return children_.size(); }
  /// Non-owning child access; nullptr when out of range.
  Widget* child(std::size_t i) const;

  /// Removes and disowns the child at `index` (later children shift down);
  /// false when out of range. Lets containers rebuild their child lists
  /// (e.g. the annotation editor re-laying out its tier lanes).
  bool remove(std::size_t index);

  /// Routes mouse/key messages to the topmost hit child that consumes
  /// them; every other kind falls through to Widget::handle_message.
  /// A capturing child (see Widget::captures_mouse) is searched first
  /// and gets mouse messages wherever the cursor is.
  bool handle_message(const Message& msg) override;

  Widget* find_capturing_widget() override;

  /// Default no-op background — override to paint a backdrop or border.
  void paint(Surface& s) override;

 protected:
  void paint_children(Surface& s) override;

 private:
  std::vector<std::unique_ptr<Widget>> children_;
};

}  // namespace gui
}  // namespace oa