#include "oa/gui/stack.hpp"

namespace oa {
namespace gui {

StackContainer::StackContainer(Orientation orientation, int spacing)
    : orientation_(orientation), spacing_(spacing < 0 ? 0 : spacing) {}

void StackContainer::set_orientation(Orientation o) {
  orientation_ = o;
  relayout();
}

void StackContainer::set_spacing(int s) {
  spacing_ = s < 0 ? 0 : s;
  relayout();
}

void StackContainer::relayout() {
  const std::size_t n = child_count();
  if (n == 0) return;
  const Rect r = bounds_;
  const int gaps = spacing_ * static_cast<int>(n - 1);
  const int main_total =
      orientation_ == Orientation::Horizontal ? r.width : r.height;
  int per = (main_total - gaps) / static_cast<int>(n);
  if (per < 0) per = 0;
  for (std::size_t i = 0; i < n; ++i) {
    Widget* c = child(i);
    const int off = static_cast<int>(i) * (per + spacing_);
    if (orientation_ == Orientation::Horizontal) {
      c->set_bounds(Rect{r.x + off, r.y, per, r.height});
    } else {
      c->set_bounds(Rect{r.x, r.y + off, r.width, per});
    }
  }
}

void StackContainer::set_bounds(const Rect& r) {
  Widget::set_bounds(r);
  relayout();
}

void StackContainer::move_by(const Point& d) {
  Widget::move_by(d);
  relayout();
}

Widget* StackContainer::add(std::unique_ptr<Widget> w) {
  Widget* raw = Container::add(std::move(w));
  relayout();
  return raw;
}

}  // namespace gui
}  // namespace oa