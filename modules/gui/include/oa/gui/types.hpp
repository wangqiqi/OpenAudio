#pragma once

#include <algorithm>
#include <cstdint>

namespace oa {
namespace gui {

/// Integer pixel position in surface coordinates.
struct Point {
  int x = 0;
  int y = 0;

  constexpr Point() = default;
  constexpr Point(int x_, int y_) : x(x_), y(y_) {}
};

inline bool operator==(Point a, Point b) { return a.x == b.x && a.y == b.y; }
inline bool operator!=(Point a, Point b) { return !(a == b); }
inline Point operator+(Point a, Point b) { return Point{a.x + b.x, a.y + b.y}; }
inline Point operator-(Point a, Point b) { return Point{a.x - b.x, a.y - b.y}; }

/// Axis-aligned rectangle in surface coordinates. Half-open: contains(p)
/// is true for x in [x, x+width), y in [y, y+height).
struct Rect {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;

  Rect() = default;
  Rect(int x_, int y_, int w_, int h_) : x(x_), y(y_), width(w_), height(h_) {}

  bool contains(Point p) const {
    return p.x >= x && p.x < x + width && p.y >= y && p.y < y + height;
  }

  bool intersects(const Rect& o) const {
    return x < o.x + o.width && o.x < x + width && y < o.y + o.height &&
           o.y < y + height;
  }

  /// Empty rect when the two do not overlap.
  Rect intersection(const Rect& o) const {
    const int x1 = std::max(x, o.x);
    const int y1 = std::max(y, o.y);
    const int x2 = std::min(x + width, o.x + o.width);
    const int y2 = std::min(y + height, o.y + o.height);
    if (x2 <= x1 || y2 <= y1) return Rect{};
    return Rect{x1, y1, x2 - x1, y2 - y1};
  }

  int right() const { return x + width; }
  int bottom() const { return y + height; }
};

inline bool operator==(const Rect& a, const Rect& b) {
  return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}
inline bool operator!=(const Rect& a, const Rect& b) { return !(a == b); }

/// 8-bit RGBA color.
struct Color {
  std::uint8_t r = 0;
  std::uint8_t g = 0;
  std::uint8_t b = 0;
  std::uint8_t a = 255;

  constexpr Color() = default;
  constexpr Color(std::uint8_t r_, std::uint8_t g_, std::uint8_t b_, std::uint8_t a_ = 255)
      : r(r_), g(g_), b(b_), a(a_) {}
};

inline bool operator==(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}
inline bool operator!=(Color a, Color b) { return !(a == b); }

/// Common named colors.
namespace colors {
inline constexpr Color black{0, 0, 0, 255};
inline constexpr Color white{255, 255, 255, 255};
inline constexpr Color red{220, 60, 50, 255};
inline constexpr Color green{70, 160, 75, 255};
inline constexpr Color blue{60, 110, 210, 255};
inline constexpr Color yellow{235, 195, 70, 255};
inline constexpr Color gray{128, 128, 128, 255};
inline constexpr Color light_gray{210, 210, 210, 255};
inline constexpr Color dark_gray{70, 70, 70, 255};
inline constexpr Color transparent{0, 0, 0, 0};
}  // namespace colors

}  // namespace gui
}  // namespace oa