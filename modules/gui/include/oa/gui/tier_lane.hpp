#pragma once

// TierLane — one horizontal lane for one oa::annotation Tier: interval
// color blocks + labels + playhead, with drag-to-create / drag-to-move /
// edge-drag-to-resize.
//
// The lane borrows its Document and looks its tier up by name on every
// operation (the tier list can change behind the editor's back). Times
// are seconds mapped onto the lane width to the right of a fixed name
// gutter; zero-length intervals render as 1px point ticks. All geometry
// is deterministic integer math so headless pixel tests can assert exact
// colors.

#include "oa/gui/types.hpp"
#include "oa/gui/widget.hpp"

#include <oa/annotation/types.hpp>

#include <cstddef>
#include <functional>
#include <string>

namespace oa {
namespace gui {

/// Fixed-width left gutter holding the tier name; the time axis starts
/// right of it.
inline constexpr int kTierGutterWidth = 50;

/// Seconds → pixel column over [0, duration) across `width` pixels.
/// Deterministic truncation; clamped at both ends.
inline int time_to_col(double t, int width, double duration) {
  if (width <= 0 || !(duration > 0.0)) return 0;
  if (!(t > 0.0)) return 0;
  if (t >= duration) return width - 1;
  return static_cast<int>(t * width / duration);
}

/// Inverse of time_to_col for column left edges: the time at the left
/// edge of `col`. col == width maps to duration.
inline double col_to_time(int col, int width, double duration) {
  if (width <= 0 || !(duration > 0.0)) return 0.0;
  if (col <= 0) return 0.0;
  if (col >= width) return duration;
  return static_cast<double>(col) * duration / width;
}

/// Fixed label palette, cycled by a label's index in its tier's
/// LabelSet — keeps palette swatches and lane blocks in sync.
inline Color label_palette_color(std::size_t index) {
  static const Color kPalette[] = {colors::blue, colors::green, colors::red,
                                   colors::yellow, colors::gray};
  constexpr std::size_t kN = sizeof(kPalette) / sizeof(kPalette[0]);
  return kPalette[index % kN];
}

/// Fill color for `label` on `tier`: palette color by LabelSet index,
/// gray for labels outside the set (permissive imports stay visible).
inline Color label_color(const annotation::Tier& tier,
                         const std::string& label) {
  const auto& labels = tier.labels.labels;
  for (std::size_t i = 0; i < labels.size(); ++i) {
    if (labels[i] == label) return label_palette_color(i);
  }
  return colors::gray;
}

/// Description of one committed lane edit, for editor-level undo/redo.
/// `index` is the interval's index within the tier *before* the edit
/// ((size_t)-1 for Create); `before`/`after` carry the interval state
/// (Create: `before` is zero, `after` the created interval; a one-drag
/// whole edit — one Down→Move→Up sequence is exactly one record).
struct EditRecord {
  // Remove is emitted by the editor (Del/Backspace), not by a lane drag.
  enum class Kind { Create, Move, Resize, Remove };
  Kind kind = Kind::Create;
  std::string tier_name;
  std::size_t index = static_cast<std::size_t>(-1);
  annotation::Interval before;
  annotation::Interval after;
};

class TierLane : public Widget {
 public:
  enum class DragMode { None, Create, Move, ResizeLeft, ResizeRight };

  /// Sentinel for "no interval selected".
  static constexpr std::size_t kNoSelection = static_cast<std::size_t>(-1);

  /// `doc` is borrowed and must outlive the lane. The tier is looked up
  /// by name; a missing tier renders as an empty lane.
  explicit TierLane(annotation::Document* doc, std::string tier_name);

  const std::string& tier_name() const { return tier_name_; }

  void set_active(bool active) { active_ = active; }
  bool active() const { return active_; }

  /// Selected interval index within the tier; kNoSelection = none.
  void set_selected_index(std::size_t index) { selected_index_ = index; }
  std::size_t selected_index() const { return selected_index_; }

  /// Label assigned to drag-created intervals (the editor syncs it from
  /// the palette / number keys).
  void set_active_label(std::string label) { active_label_ = std::move(label); }
  const std::string& active_label() const { return active_label_; }

  /// Playhead in seconds; negative hides the line.
  void set_cursor_sec(double sec) { cursor_sec_ = sec; }
  double cursor_sec() const { return cursor_sec_; }

  bool dragging() const { return drag_mode_ != DragMode::None; }
  bool captures_mouse() const override { return dragging(); }

  /// Fired after a committed model edit (create / move / resize).
  void set_on_edit(std::function<void()> cb) { on_edit_ = std::move(cb); }
  /// Fired with the edit record right before on_edit — the editor's undo
  /// command stack consumes it there (single drag = single record).
  void set_on_commit(std::function<void(const EditRecord&)> cb) {
    on_commit_ = std::move(cb);
  }
  /// Fired with the new selection (kNoSelection = cleared).
  void set_on_selection(std::function<void(std::size_t)> cb) {
    on_selection_ = std::move(cb);
  }
  /// Fired when the gutter is clicked (the editor activates this tier).
  void set_on_gutter_click(std::function<void()> cb) {
    on_gutter_click_ = std::move(cb);
  }

  bool handle_message(const Message& msg) override;
  void paint(oa::gui::Surface& s) override;

 private:
  const annotation::Tier* tier() const;
  double duration() const { return doc_ ? doc_->audio().duration_sec : 0.0; }
  int map_width() const { return bounds_.width - kTierGutterWidth; }
  int col_at(Point p) const;
  /// Block columns [c0, c1) for an interval (c1 > c0 always; point
  /// intervals and sub-pixel spans get 1px).
  void block_cols(const annotation::Interval& iv, int& c0, int& c1) const;
  void begin_drag(DragMode mode, std::size_t index, int col);
  void commit_drag();
  void select_committed(const annotation::Interval& iv);

  annotation::Document* doc_ = nullptr;
  std::string tier_name_;
  bool active_ = false;
  std::size_t selected_index_ = kNoSelection;
  std::string active_label_;
  double cursor_sec_ = -1.0;

  DragMode drag_mode_ = DragMode::None;
  std::size_t drag_index_ = kNoSelection;
  int drag_anchor_col_ = 0;  // press column (Create: anchor column)
  int drag_cur_col_ = 0;

  std::function<void()> on_edit_;
  std::function<void(const EditRecord&)> on_commit_;
  std::function<void(std::size_t)> on_selection_;
  std::function<void()> on_gutter_click_;
};

}  // namespace gui
}  // namespace oa