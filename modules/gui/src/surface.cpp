#include "oa/gui/surface.hpp"

#include <algorithm>

namespace oa {
namespace gui {

Surface::Surface() = default;
Surface::~Surface() = default;

void Surface::push_clip(const Rect& r) {
  const Rect cur = clip_.empty() ? Rect{0, 0, width(), height()} : clip_.back();
  clip_.push_back(cur.intersection(r));
}

void Surface::pop_clip() {
  if (!clip_.empty()) clip_.pop_back();
}

Rect Surface::clip() const {
  if (clip_.empty()) return Rect{0, 0, width(), height()};
  return clip_.back();
}

RasterSurface::RasterSurface(int width, int height)
    : width_(std::max(0, width)),
      height_(std::max(0, height)),
      px_(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_) * 4, 0) {}

void RasterSurface::put(int x, int y, Color c) {
  std::uint8_t* p = &px_[(static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
                          static_cast<std::size_t>(x)) *
                         4];
  p[0] = c.r;
  p[1] = c.g;
  p[2] = c.b;
  p[3] = c.a;
}

void RasterSurface::fill(Color c) {
  const Rect cl = clip();
  for (int y = cl.y; y < cl.bottom(); ++y) {
    for (int x = cl.x; x < cl.right(); ++x) put(x, y, c);
  }
}

void RasterSurface::fill_rect(const Rect& r, Color c) {
  const Rect cl = r.intersection(clip());
  for (int y = cl.y; y < cl.bottom(); ++y) {
    for (int x = cl.x; x < cl.right(); ++x) put(x, y, c);
  }
}

void RasterSurface::set_pixel(Point p, Color c) {
  if (!clip().contains(p)) return;
  put(p.x, p.y, c);
}

Color RasterSurface::pixel_at(Point p) const {
  if (p.x < 0 || p.y < 0 || p.x >= width_ || p.y >= height_) return colors::transparent;
  const std::size_t i = static_cast<std::size_t>(p.y) * static_cast<std::size_t>(width_) +
                        static_cast<std::size_t>(p.x);
  return Color{px_[i * 4], px_[i * 4 + 1], px_[i * 4 + 2], px_[i * 4 + 3]};
}

}  // namespace gui
}  // namespace oa