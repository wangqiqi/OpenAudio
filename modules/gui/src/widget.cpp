#include "oa/gui/widget.hpp"

namespace oa {
namespace gui {
namespace {

/// Mouse/key events are routed by cursor position; everything else
/// (Paint/Timer/Quit/User) goes to the widget itself.
bool is_positional(const Message& msg) {
  switch (msg.type) {
    case MessageType::MouseMove:
    case MessageType::MouseDown:
    case MessageType::MouseUp:
    case MessageType::KeyDown:
      return true;
    default:
      return false;
  }
}

}  // namespace

Widget::~Widget() = default;

bool Widget::hit_test(Point p) const {
  return visible_ && enabled_ && bounds_.contains(p);
}

bool Widget::handle_message(const Message&) { return false; }

void Widget::paint_children(Surface&) {}

void Widget::paint_tree(Surface& s) {
  if (!visible_) return;
  s.push_clip(bounds_);
  paint(s);
  paint_children(s);
  s.pop_clip();
}

Container::Container() = default;
Container::~Container() = default;

Widget* Container::add(std::unique_ptr<Widget> w) {
  if (!w) return nullptr;
  w->parent_ = this;
  Widget* raw = w.get();
  children_.push_back(std::move(w));
  return raw;
}

Widget* Container::child(std::size_t i) const {
  return i < children_.size() ? children_[i].get() : nullptr;
}

bool Container::remove(std::size_t index) {
  if (index >= children_.size()) return false;
  children_.erase(children_.begin() + static_cast<std::ptrdiff_t>(index));
  return true;
}

bool Container::handle_message(const Message& msg) {
  if (is_positional(msg)) {
    // A capturing child (pressed button, dragged slider) gets mouse
    // messages first, wherever the cursor is — otherwise a release
    // outside the widget would never arrive and it would stay stuck.
    if (Widget* cap = find_capturing_widget()) {
      if (cap->handle_message(msg)) return true;
    }
    // Topmost (last added) hit child gets first refusal; a child that
    // does not consume lets the next candidate try.
    for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
      Widget* c = it->get();
      if (c->hit_test(msg.pos) && c->handle_message(msg)) return true;
    }
  }
  return Widget::handle_message(msg);
}

Widget* Container::find_capturing_widget() {
  // Reverse add order = topmost first; nested containers recurse, so a
  // capturer buried two levels down is still found.
  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    Widget* c = it->get();
    if (c->captures_mouse()) return c;
    if (Widget* deeper = c->find_capturing_widget()) return deeper;
  }
  return nullptr;
}

void Container::paint(Surface&) {}

void Container::paint_children(Surface& s) {
  for (auto& c : children_) c->paint_tree(s);
}

}  // namespace gui
}  // namespace oa