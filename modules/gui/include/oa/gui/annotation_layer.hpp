#pragma once

#include "message.hpp"
#include "types.hpp"
#include "widget.hpp"

#include <oa/core/status.hpp>
#include <oa/core/types.hpp>

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace oa {
namespace gui {

/// One annotation: a frame position plus an optional text label. The text
/// is stored now (TASK-005 persistence serializes it); rendering shows
/// markers only.
struct Annotation {
  int frame = 0;
  std::string text;
};

/// Overlay widget that marks positions on a timeline: renders one tick
/// per annotation and turns clicks into edits — clicking within
/// kNearColumns of an existing marker removes it (leftmost match),
/// clicking anywhere else adds one at the clicked frame. Items stay
/// sorted by frame.
///
/// The timeline buffer is borrowed (non-owning) and used only for the
/// frame ↔ column mapping; a null or empty buffer disables painting and
/// clicks. on_changed fires after every click-driven add/remove — the
/// model APIs (add/remove_at/clear) stay silent so bulk app edits don't
/// trigger persistence feedback.
class AnnotationLayer : public Widget {
 public:
  /// Marker tick height in pixels (capped at the widget height).
  static constexpr int kMarkerHeight = 6;
  /// Click-to-marker distance (pixels) that counts as "near" → remove.
  static constexpr int kNearColumns = 3;

  explicit AnnotationLayer(const oa::AudioBuffer* timeline = nullptr);

  /// Timeline buffer to paint beneath the markers. No in-tree consumer yet
  /// (the constructor takes it directly) — kept on the public API surface
  /// for hosts that swap the timeline after construction (ROADMAP A-10).
  void set_timeline(const oa::AudioBuffer* t) { timeline_ = t; }
  const oa::AudioBuffer* timeline() const { return timeline_; }

  // --- model ---

  std::size_t size() const { return items_.size(); }
  const Annotation& at(std::size_t i) const { return items_[i]; }
  const std::vector<Annotation>& annotations() const { return items_; }
  void clear() { items_.clear(); }
  /// Insert an annotation, keeping the list sorted by frame. Silent.
  void add(Annotation a);
  /// Remove by index; false when out of range. Silent.
  bool remove_at(std::size_t i);

  void set_on_changed(std::function<void()> cb) { on_changed_ = std::move(cb); }

  void set_marker_color(Color c) { marker_color_ = c; }
  Color marker_color() const { return marker_color_; }

  // --- widget ---

  void paint(Surface& s) override;
  bool handle_message(const Message& msg) override;

 private:
  /// Frame for a column relative to bounds (clamped).
  int frame_at(int column) const;
  /// Column (relative to bounds) for a frame (clamped).
  int column_of_frame(int frame) const;

  const oa::AudioBuffer* timeline_ = nullptr;
  std::vector<Annotation> items_;
  std::function<void()> on_changed_;
  Color marker_color_ = colors::yellow;
};

// --- persistence: the "oa-gui-annotations v1" line format ---
//
// A file is the header line `# oa-gui-annotations v1`, then one
// `<frame>[ <text>]` line per annotation — the text is the rest of the
// line (may be empty; no separator space is written when it is). Comment
// (`#`) and blank lines are ignored; CRLF is accepted. CR/LF inside text
// are sanitized to spaces on save, so every annotation stays on one line.
//
// save() writes the current model. load() replaces the model and re-sorts
// by frame (files may be hand-edited or unsorted); on any error the model
// is left untouched. Errors are reported via Status — no exceptions.
Status save_annotations(const std::string& path, const AnnotationLayer& layer);
Status load_annotations(const std::string& path, AnnotationLayer& layer);

}  // namespace gui
}  // namespace oa