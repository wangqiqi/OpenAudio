#pragma once

#include "surface.hpp"
#include "types.hpp"

#include <string_view>

namespace oa {
namespace gui {
namespace font {

/// Built-in 5x7 bitmap font covering printable ASCII (0x20..0x7E).
/// Glyph data is hand-authored for this repo (see src/font.cpp) — no
/// third-party font tables. Unknown / non-ASCII characters advance
/// without painting, so callers never crash on odd input.
inline constexpr int kCharWidth = 5;
inline constexpr int kCharHeight = 7;
/// Per-glyph stride including the 1px inter-character gap.
inline constexpr int kCharAdvance = 6;
inline constexpr unsigned char kFirstChar = 0x20;
inline constexpr unsigned char kLastChar = 0x7E;

/// True when a glyph exists for c (printable ASCII).
bool has_char(char c);

/// Rendered width in pixels: advance * n minus the trailing gap.
/// 0 for empty text.
int text_width(std::string_view text);

/// Draw text with its top-left glyph corner at origin, surface
/// coordinates. Respects the surface clip stack (text wider than a
/// widget's bounds is cut off, not wrapped).
void draw(Surface& s, std::string_view text, Point origin, Color color);

}  // namespace font
}  // namespace gui
}  // namespace oa