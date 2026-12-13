#pragma once

#include "types.hpp"

#include <cstdint>
#include <vector>

namespace oa {
namespace gui {

/// Abstract pixel target widgets paint into — the seam that keeps painting
/// decoupled from any window system (GuiLite-style separation, re-expressed
/// for headless testing). Every draw op is clipped to the innermost clip
/// rect; containers push a clip per child so nothing bleeds outside a
/// parent's bounds.
class Surface {
 public:
  virtual ~Surface();

  virtual int width() const = 0;
  virtual int height() const = 0;

  /// Fill the entire surface (respecting the current clip).
  virtual void fill(Color c) = 0;
  /// Fill an axis-aligned rect, surface coordinates (clipped).
  virtual void fill_rect(const Rect& r, Color c) = 0;
  virtual void set_pixel(Point p, Color c) = 0;

  /// Push a clip rect (intersected with the current clip). Balance with
  /// pop_clip(); popping an empty stack is a no-op.
  void push_clip(const Rect& r);
  void pop_clip();
  /// Innermost clip rect (full surface when nothing was pushed).
  Rect clip() const;

 protected:
  Surface();

 private:
  std::vector<Rect> clip_;
};

/// Headless RGBA8 surface (row-major, 4 bytes/pixel, alpha in the last
/// byte). The CI-testable target and the backing store future window
/// backends (X11/SDL) will blit from.
class RasterSurface final : public Surface {
 public:
  explicit RasterSurface(int width, int height);

  int width() const override { return width_; }
  int height() const override { return height_; }
  void fill(Color c) override;
  void fill_rect(const Rect& r, Color c) override;
  void set_pixel(Point p, Color c) override;

  /// Unclipped read for tests / compositing; out-of-bounds reads return
  /// transparent black.
  Color pixel_at(Point p) const;

  std::uint8_t* data() { return px_.data(); }
  const std::uint8_t* data() const { return px_.data(); }

 private:
  void put(int x, int y, Color c);

  int width_ = 0;
  int height_ = 0;
  std::vector<std::uint8_t> px_;
};

}  // namespace gui
}  // namespace oa