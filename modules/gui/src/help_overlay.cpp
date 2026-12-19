#include "oa/gui/help_overlay.hpp"

#include "oa/gui/annotation_editor.hpp"
#include "oa/gui/font.hpp"

namespace oa {
namespace gui {

// The strip is sized to cover the editor's status line exactly while
// shown; pin the equality so a kStatusHeight change cannot silently
// break the overlay's coverage (SPRINT-19 review follow-up).
static_assert(kHelpOverlayHeight == AnnotationEditor::kStatusHeight,
              "help strip must cover the editor status line");

void draw_help_overlay(Surface& s, const HelpEntry* entries, std::size_t count) {
  const int h = s.height();
  if (h < kHelpOverlayHeight) return;  // too short for a strip: skip
  const Rect bar{0, h - kHelpOverlayHeight, s.width(), kHelpOverlayHeight};
  s.fill_rect(bar, colors::dark_gray);

  const Point pen0{4, bar.y + (kHelpOverlayHeight - font::kCharHeight) / 2};
  Point pen = pen0;
  for (std::size_t i = 0; i < count; ++i) {
    if (i > 0) pen.x += 2 * font::kCharAdvance;  // gap between pairs
    font::draw(s, entries[i].key, pen, colors::white);
    pen.x += font::text_width(entries[i].key) + font::kCharAdvance;
    font::draw(s, entries[i].action, pen, colors::light_gray);
    pen.x += font::text_width(entries[i].action);
  }
}

}  // namespace gui
}  // namespace oa
