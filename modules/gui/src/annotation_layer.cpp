#include "oa/gui/annotation_layer.hpp"

#include "oa/gui/sample_map.hpp"

#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <utility>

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

namespace {

constexpr const char kAnnotationFileHeader[] = "# oa-gui-annotations v1";

// Atomic replace: write "<path>.tmp", flush, then rename over the target so
// a crash mid-save cannot destroy a previously saved annotation file. The
// annotation module carries the same helper in its private
// src/formats/atomic_write.hpp; this local copy keeps oa::gui from reaching
// into another module's private headers (module-boundary rule).
Status atomic_write_text(const std::string& path, const std::string& content) {
  const std::string tmp = path + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) {
      return Status::error(StatusCode::IoError,
                           "save_annotations: cannot open '" + path + "'");
    }
    out << content;
    out.flush();
    if (!out) {
      std::remove(tmp.c_str());
      return Status::error(StatusCode::IoError,
                           "save_annotations: write failed for '" + path + "'");
    }
  }
  if (std::rename(tmp.c_str(), path.c_str()) != 0) {
    std::remove(tmp.c_str());
    return Status::error(StatusCode::IoError,
                         "save_annotations: cannot replace '" + path + "'");
  }
  return Status::OK();
}

}  // namespace

Status save_annotations(const std::string& path, const AnnotationLayer& layer) {
  std::string out;
  out += kAnnotationFileHeader;
  out += "\n";
  for (const Annotation& a : layer.annotations()) {
    out += std::to_string(a.frame);
    std::string text = a.text;
    for (char& c : text) {
      if (c == '\n' || c == '\r') c = ' ';  // one line per annotation
    }
    if (!text.empty()) {
      out += ' ';
      out += text;
    }
    out += "\n";
  }
  return atomic_write_text(path, out);
}

Status load_annotations(const std::string& path, AnnotationLayer& layer) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return Status::error(StatusCode::IoError,
                         "load_annotations: cannot open '" + path + "'");
  }

  std::string line;
  if (!std::getline(in, line)) {
    return Status::error(StatusCode::InvalidArg,
                         "load_annotations: empty file '" + path + "'");
  }
  if (!line.empty() && line.back() == '\r') line.pop_back();
  if (line != kAnnotationFileHeader) {
    if (line.rfind("# oa-gui-annotations v", 0) == 0) {
      return Status::error(StatusCode::InvalidArg,
                           "load_annotations: unsupported version in '" + path + "'");
    }
    return Status::error(StatusCode::InvalidArg,
                         "load_annotations: bad header in '" + path + "'");
  }

  // Parse everything first; only touch the model on full success.
  std::vector<Annotation> items;
  int line_no = 1;
  while (std::getline(in, line)) {
    ++line_no;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty() || line[0] == '#') continue;  // blank / comment

    // Frame token = up to the first space; the text is everything after
    // exactly one separating space (so a text starting with a space
    // survives the round-trip). No space at all = empty text.
    const std::size_t sp = line.find(' ');
    const std::string frame_tok = (sp == std::string::npos) ? line : line.substr(0, sp);
    const std::string text = (sp == std::string::npos) ? std::string() : line.substr(sp + 1);

    const std::string where =
        path + ":" + std::to_string(line_no);
    if (frame_tok.empty()) {
      return Status::error(StatusCode::InvalidArg,
                           "load_annotations: missing frame at " + where);
    }
    long long value = 0;
    for (const char c : frame_tok) {
      if (c < '0' || c > '9') {
        return Status::error(StatusCode::InvalidArg,
                             "load_annotations: bad frame '" + frame_tok + "' at " + where);
      }
      value = value * 10 + (c - '0');
      if (value > INT_MAX) {
        return Status::error(StatusCode::InvalidArg,
                             "load_annotations: frame out of range at " + where);
      }
    }
    items.push_back(Annotation{static_cast<int>(value), text});
  }

  layer.clear();
  for (Annotation& a : items) layer.add(std::move(a));  // add() keeps sorted
  return Status::OK();
}

}  // namespace gui
}  // namespace oa