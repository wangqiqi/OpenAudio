#pragma once

// AnnotationEditor — a complete editable view over an oa::annotation::Document:
//
//   ┌──────────────────────────────┐
//   │ WaveformView (+ playhead)    │  click = move playhead
//   ├──────────────────────────────┤
//   │ TierLane: events             │  drag empty = create, drag body =
//   │ TierLane: speaker            │  move, drag edge = resize, click =
//   │ ...one lane per tier         │  select, gutter click = activate
//   ├──────────────────────────────┤
//   │ LabelPalette (swatches)      │  click swatch = pick label
//   │ status line                  │
//   └──────────────────────────────┘
//
// Keyboard: Tab cycles the active tier, 1-9 pick a label, Del/Backspace
// deletes the selection, Space toggles playhead transport (Timer ticks
// advance it by kPlayStepSec, looping at the end). No undo in v1.
//
// The editor borrows its Document (non-owning). Model edits go through
// the Document API and fire on_changed; programmatic setters stay
// silent (Slider convention). Fully headless-testable: everything is
// deterministic geometry driven by injected Messages.

#include "oa/gui/tier_lane.hpp"
#include "oa/gui/widget.hpp"
#include "oa/gui/waveform_view.hpp"

#include <oa/annotation/types.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace oa {
namespace gui {

/// Platform-neutral key codes (ASCII-based; window backends map native
/// keys onto these).
namespace keys {
inline constexpr int kBackspace = 8;
inline constexpr int kTab = 9;
inline constexpr int kEnter = 13;
inline constexpr int kEscape = 27;
inline constexpr int kSpace = 32;
inline constexpr int kDelete = 127;  // ASCII DEL
}  // namespace keys

class AnnotationEditor : public Container {
 public:
  static constexpr std::size_t kNoSelection = TierLane::kNoSelection;
  /// Fixed strip heights (px).
  static constexpr int kPaletteHeight = 24;
  static constexpr int kStatusHeight = 16;
  /// Playhead step per Timer tick while playing (seconds).
  static constexpr double kPlayStepSec = 0.1;

  /// `doc` may be null (empty editor); attach later with set_document().
  explicit AnnotationEditor(annotation::Document* doc = nullptr);

  /// Attaches a document and rebuilds all lanes. Resets selection,
  /// playstate and playhead (silent).
  void set_document(annotation::Document* doc);
  /// Rebuilds lanes after the tier list changed behind the editor's back
  /// (add_tier / remove_tier called directly on the document).
  void refresh();

  void set_waveform(const oa::AudioBuffer* w);
  WaveformView* waveform() const { return wave_; }
  Widget* palette() const { return palette_; }

  std::size_t lane_count() const { return lanes_.size(); }
  TierLane* lane(std::size_t i) const {
    return i < lanes_.size() ? lanes_[i] : nullptr;
  }

  std::size_t active_tier_index() const { return active_tier_; }
  std::string active_tier_name() const;
  std::size_t selected_index() const { return selected_index_; }

  const std::string& active_label() const { return active_label_; }
  /// Sets the label for new intervals + the palette highlight. Silent.
  /// When the active tier has a LabelSet that doesn't contain it, the
  /// first label wins (sync_active_tier fallback).
  void set_active_label(std::string label);

  bool playing() const { return playing_; }
  double cursor_sec() const { return cursor_sec_; }
  /// Moves the playhead (negative hides it). Silent.
  void set_cursor_sec(double sec);

  /// Fired on committed model edits (create / move / resize / delete).
  void set_on_changed(std::function<void()> cb) { on_changed_ = std::move(cb); }

  bool handle_message(const Message& msg) override;
  Widget* add(std::unique_ptr<Widget> w) override;
  void set_bounds(const Rect& r) override;
  void move_by(const Point& d) override;
  void paint(oa::gui::Surface& s) override;

 private:
  void rebuild();
  void relayout();
  void sync_active_tier();
  void sync_cursor();
  void push_selection();
  bool handle_key(const Message& msg);
  bool handle_timer(const Message& msg);
  bool any_dragging() const;
  const annotation::Tier* active_tier() const;
  std::string status_text() const;

  annotation::Document* doc_ = nullptr;
  WaveformView* wave_ = nullptr;  // owned child (top strip)
  Widget* palette_ = nullptr;     // owned child (LabelPalette)
  std::vector<TierLane*> lanes_;  // owned children, parallel to doc tiers
  std::size_t active_tier_ = 0;
  std::size_t selected_index_ = kNoSelection;
  std::string active_label_;
  bool playing_ = false;
  double cursor_sec_ = -1.0;  // hidden until set
  int wave_bottom_ = 0;       // surface y of the wave strip bottom
  std::function<void()> on_changed_;
};

}  // namespace gui
}  // namespace oa