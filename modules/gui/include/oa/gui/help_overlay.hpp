#pragma once

#include "surface.hpp"
#include "types.hpp"

#include <cstddef>
#include <string_view>

namespace oa {
namespace gui {

/// One "key — action" hint rendered by draw_help_overlay.
struct HelpEntry {
  std::string_view key;    ///< key name as shown, e.g. "Space"
  std::string_view action; ///< what it does, e.g. "play/pause"
};

/// Height of the bottom help overlay strip (px). Matches the annotator
/// editor's status line so the overlay cleanly covers it while shown
/// (pinned by a static_assert in annotation_editor.cpp); the player has
/// free space at the bottom either way.
inline constexpr int kHelpOverlayHeight = 16;

/// Paint a full-width key-help strip along the bottom of the surface:
/// dark backdrop, then "key action" pairs joined by two spaces (key in
/// white, action in light gray), vertically centered, 4px left pad. Text
/// past the surface width clips (font::draw respects the clip stack).
///
/// Pure paint — no state, no hit-testing: callers own the visible flag
/// and the key toggle (both interactive samples use '?'). Deterministic
/// and headless-testable. A surface shorter than the strip paints
/// nothing; an empty entry list still paints the bare strip.
void draw_help_overlay(Surface& s, const HelpEntry* entries, std::size_t count);

}  // namespace gui
}  // namespace oa
