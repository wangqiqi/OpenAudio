#include "oa/gui/annotation_layer.hpp"

#include "oa/gui/sample_map.hpp"

#include <algorithm>
#include <cstdlib>

namespace oa {
namespace gui {

AnnotationLayer::AnnotationLayer(const oa::AudioBuffer* timeline) : timeline_(timeline) {}

void AnnotationLayer::add(Annotation a) {
  const auto it = std::lower_bound(
      items_.begin(), items_.end(), a.frame,
      [](const Annotation& x, int frame) { return x.frame < frame; });
  items_.insert(it, std::move(a));
}

bool AnnotationLayer::remove_at(std::size_t i) {
  if (i >= items_.size()) return false;
  items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(i));
  return true;
}

int AnnotationLayer::frame_at(int column) const {
  const oa::AudioBuffer* t = timeline_;
  if (!t) return 0;
  return column_to_frame(column, bounds_.width, t->num_frames());
}

int AnnotationLayer::column_of_frame(int frame) const {
  const oa::AudioBuffer* t = timeline_;
  if (!t) return 0;
  return frame_to_column(frame, bounds_.width, t->num_frames());
}

void AnnotationLayer::paint(Surface& s) {
  const oa::AudioBuffer* t = timeline_;
  if (!t || t->empty() || bounds_.width <= 0 || bounds_.height <= 0) return;
  const int h = bounds_.height < kMarkerHeight ? bounds_.height : kMarkerHeight;
  for (const Annotation& a : items_) {
    const int x = bounds_.x + column_of_frame(a.frame);
    s.fill_rect(Rect{x, bounds_.y, 1, h}, marker_color_);
  }
}

bool AnnotationLayer::handle_message(const Message& msg) {
  if (msg.type != MessageType::MouseDown || !hit_test(msg.pos)) return false;
  const oa::AudioBuffer* t = timeline_;
  if (!t || t->empty() || bounds_.width <= 0) return false;  // no mapping
  const int col = msg.pos.x - bounds_.x;

  // Near an existing marker → remove it (leftmost match wins).
  for (std::size_t i = 0; i < items_.size(); ++i) {
    const int d = col - column_of_frame(items_[i].frame);
    const int ad = d < 0 ? -d : d;
    if (ad <= kNearColumns) {
      items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(i));
      if (on_changed_) on_changed_();
      return true;
    }
  }

  // Otherwise add at the clicked frame (sorted insert).
  Annotation a;
  a.frame = frame_at(col);
  const auto it = std::lower_bound(
      items_.begin(), items_.end(), a.frame,
      [](const Annotation& x, int frame) { return x.frame < frame; });
  items_.insert(it, std::move(a));
  if (on_changed_) on_changed_();
  return true;
}

}  // namespace gui
}  // namespace oa