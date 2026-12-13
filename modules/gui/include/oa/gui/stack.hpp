#pragma once

#include "widget.hpp"

#include <memory>

namespace oa {
namespace gui {

/// Layout direction for StackContainer.
enum class Orientation { Horizontal, Vertical };

/// Container that divides its main axis equally among children, with an
/// optional spacing gap. Every set_bounds / move_by / add re-runs the
/// layout, so parents can be positioned freely and children follow.
/// Deterministic: integer division, leftover pixels are dropped.
///
/// For free placement (absolute child positions) use a plain Container
/// and set child bounds yourself — that is the "free" layout half.
class StackContainer : public Container {
 public:
  explicit StackContainer(Orientation orientation, int spacing = 0);

  Orientation orientation() const { return orientation_; }
  void set_orientation(Orientation o);
  int spacing() const { return spacing_; }
  void set_spacing(int s);

  /// Re-divide the main axis equally among the current children.
  void relayout();

  void set_bounds(const Rect& r) override;
  void move_by(const Point& d) override;
  Widget* add(std::unique_ptr<Widget> w) override;

 private:
  Orientation orientation_;
  int spacing_ = 0;
};

}  // namespace gui
}  // namespace oa