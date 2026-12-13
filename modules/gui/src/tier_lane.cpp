#include "oa/gui/tier_lane.hpp"

#include "oa/gui/font.hpp"

#include <algorithm>

namespace oa {
namespace gui {
namespace {

/// Resize grab zone (px) around an interval's edges.
constexpr int kEdgePx = 4;
/// Vertical padding of interval blocks inside a lane.
constexpr int kBlockPad = 2;

/// Truncates s to at most max_w pixels (whole characters only).
std::string fit_text(const std::string& s, int max_w) {
  if (max_w <= 0 || font::text_width(s) <= max_w) return s;
  std::string out;
  for (char c : s) {
    if (font::text_width(out + c) > max_w) break;
    out += c;
  }
  return out;
}

/// 1px black border around rect q.
void outline(Surface& s, const Rect& q, Color c) {
  s.fill_rect(Rect{q.x, q.y, q.width, 1}, c);
  s.fill_rect(Rect{q.x, q.bottom() - 1, q.width, 1}, c);
  s.fill_rect(Rect{q.x, q.y, 1, q.height}, c);
  s.fill_rect(Rect{q.right() - 1, q.y, 1, q.height}, c);
}

}  // namespace

TierLane::TierLane(annotation::Document* doc, std::string tier_name)
    : doc_(doc), tier_name_(std::move(tier_name)) {}

const annotation::Tier* TierLane::tier() const {
  return doc_ ? doc_->find_tier(tier_name_) : nullptr;
}

int TierLane::col_at(Point p) const {
  const int map_w = map_width();
  if (map_w <= 0) return 0;
  return std::clamp(p.x - bounds_.x - kTierGutterWidth, 0, map_w - 1);
}

void TierLane::block_cols(const annotation::Interval& iv, int& c0,
                          int& c1) const {
  const int map_w = map_width();
  c0 = time_to_col(iv.start, map_w, duration());
  c1 = (iv.end > iv.start)
           ? std::max(time_to_col(iv.end, map_w, duration()), c0 + 1)
           : c0 + 1;  // point tick (or malformed span) → 1px
  if (c1 > map_w) c1 = map_w;
}

bool TierLane::handle_message(const Message& msg) {
  const annotation::Tier* t = tier();
  if (!t || !(duration() > 0.0) || map_width() <= 0) return false;

  switch (msg.type) {
    case MessageType::MouseDown: {
      if (msg.button != 0 || !hit_test(msg.pos)) return false;
      if (msg.pos.x - bounds_.x < kTierGutterWidth) {
        if (on_gutter_click_) on_gutter_click_();
        return true;
      }
      const int col = col_at(msg.pos);
      const auto& ivs = doc_->intervals(tier_name_);
      for (std::size_t i = 0; i < ivs.size(); ++i) {
        int c0, c1;
        block_cols(ivs[i], c0, c1);
        const bool is_point = !(ivs[i].end > ivs[i].start);
        if (!is_point) {
          // Edge zones win over the body (left edge first — deterministic).
          if (col - c0 >= -kEdgePx && col - c0 < kEdgePx) {
            begin_drag(DragMode::ResizeLeft, i, col);
            return true;
          }
          if (col - c1 >= -kEdgePx && col - c1 < kEdgePx) {
            begin_drag(DragMode::ResizeRight, i, col);
            return true;
          }
        }
        if (col >= c0 && col < c1) {
          begin_drag(DragMode::Move, i, col);
          return true;
        }
      }
      // Empty space: create drag (selection clears immediately).
      begin_drag(DragMode::Create, kNoSelection, col);
      return true;
    }
    case MessageType::MouseMove:
      if (drag_mode_ == DragMode::None) return false;
      drag_cur_col_ = col_at(msg.pos);
      return true;
    case MessageType::MouseUp:
      if (drag_mode_ == DragMode::None) return false;
      commit_drag();
      return true;
    default:
      return false;
  }
}

void TierLane::begin_drag(DragMode mode, std::size_t index, int col) {
  drag_mode_ = mode;
  drag_index_ = index;
  drag_anchor_col_ = col;
  drag_cur_col_ = col;
  if (mode == DragMode::Create) {
    if (on_selection_) on_selection_(kNoSelection);
  } else {
    selected_index_ = index;
    if (on_selection_) on_selection_(index);
  }
}

void TierLane::commit_drag() {
  const DragMode mode = drag_mode_;
  const std::size_t idx = drag_index_;
  const int a = drag_anchor_col_;
  const int b = drag_cur_col_;
  drag_mode_ = DragMode::None;

  const annotation::Tier* t = tier();
  const int map_w = map_width();
  const double dur = duration();
  if (!t || map_w <= 0 || !(dur > 0.0)) return;

  if (mode == DragMode::Create) {
    const int lo = std::min(a, b);
    const int hi = std::max(a, b);
    if (hi <= lo) return;  // pure click — nothing to create
    annotation::Interval iv;
    iv.start = col_to_time(lo, map_w, dur);
    iv.end = col_to_time(hi + 1, map_w, dur);
    iv.label = active_label_;
    if (!doc_->add_interval(tier_name_, iv).ok()) return;
    EditRecord rec;
    rec.kind = EditRecord::Kind::Create;
    rec.tier_name = tier_name_;
    rec.after = iv;
    select_committed(iv);
    if (on_commit_) on_commit_(rec);
    if (on_edit_) on_edit_();
    return;
  }

  if (idx == kNoSelection) return;
  const auto& ivs = doc_->intervals(tier_name_);
  if (idx >= ivs.size()) return;
  annotation::Interval before = ivs[idx];  // copy — mutation invalidates refs
  annotation::Interval after = before;

  if (mode == DragMode::Move) {
    const double delta = static_cast<double>(b - a) * dur / map_w;
    const double len = before.end - before.start;
    const double ns = std::clamp(before.start + delta, 0.0, dur - len);
    if (ns == before.start) return;  // no-op
    if (!doc_->move_interval(tier_name_, idx, ns).ok()) return;
    after.start = ns;
    after.end = ns + len;
  } else {
    const double tc = col_to_time(b, map_w, dur);
    if (mode == DragMode::ResizeLeft) {
      after.start = std::clamp(tc, 0.0, before.end);
    } else {
      after.end = std::clamp(tc, before.start, dur);
    }
    const auto& cur = doc_->intervals(tier_name_)[idx];
    if (cur.start == after.start && cur.end == after.end) return;  // no-op
    doc_->remove_interval(tier_name_, idx);
    doc_->add_interval(tier_name_, after);  // times clamped valid; cannot fail
  }
  EditRecord rec;
  rec.kind = mode == DragMode::Move ? EditRecord::Kind::Move
                                    : EditRecord::Kind::Resize;
  rec.tier_name = tier_name_;
  rec.index = idx;
  rec.before = before;
  rec.after = after;
  select_committed(after);
  if (on_commit_) on_commit_(rec);
  if (on_edit_) on_edit_();
}

void TierLane::select_committed(const annotation::Interval& iv) {
  const auto& ivs = doc_->intervals(tier_name_);
  for (std::size_t i = 0; i < ivs.size(); ++i) {
    if (ivs[i].start == iv.start && ivs[i].end == iv.end &&
        ivs[i].label == iv.label) {
      selected_index_ = i;
      if (on_selection_) on_selection_(i);
      return;
    }
  }
  selected_index_ = kNoSelection;
  if (on_selection_) on_selection_(kNoSelection);
}

void TierLane::paint(oa::gui::Surface& s) {
  const Rect r = bounds_;
  // Body + gutter + active stripe.
  s.fill_rect(r, colors::white);
  s.fill_rect(Rect{r.x, r.y, kTierGutterWidth, r.height}, colors::light_gray);
  if (active_) s.fill_rect(Rect{r.x, r.y, 2, r.height}, colors::blue);

  // Tier name in the gutter.
  font::draw(s, fit_text(tier_name_, kTierGutterWidth - 8),
             Point{r.x + 6, r.y + (r.height - font::kCharHeight) / 2},
             active_ ? colors::blue : colors::black);

  const annotation::Tier* t = tier();
  const int map_w = map_width();
  const double dur = duration();
  if (!t || map_w <= 0 || !(dur > 0.0)) return;

  const int by = r.y + kBlockPad;
  const int bh = r.height - 2 * kBlockPad;
  if (bh <= 0) return;

  // Interval blocks (+ label text when it fits).
  const auto& ivs = doc_->intervals(tier_name_);
  for (std::size_t i = 0; i < ivs.size(); ++i) {
    int c0, c1;
    block_cols(ivs[i], c0, c1);
    const Rect block{r.x + kTierGutterWidth + c0, by, c1 - c0, bh};
    s.fill_rect(block, label_color(*t, ivs[i].label));
    if (i == selected_index_) outline(s, Rect{block.x - 1, block.y - 1,
                                              block.width + 2, block.height + 2},
                                      colors::black);
    const int tw = font::text_width(ivs[i].label);
    if (tw + 6 <= block.width) {
      font::draw(s, ivs[i].label,
                 Point{block.x + 3,
                       r.y + (r.height - font::kCharHeight) / 2},
                 colors::black);
    }
  }

  // Drag preview (ghost block + outline at the tentative position).
  if (drag_mode_ != DragMode::None) {
    annotation::Interval pv;
    bool have = false;
    if (drag_mode_ == DragMode::Create) {
      const int lo = std::min(drag_anchor_col_, drag_cur_col_);
      const int hi = std::max(drag_anchor_col_, drag_cur_col_);
      if (hi > lo) {
        pv.start = col_to_time(lo, map_w, dur);
        pv.end = col_to_time(hi + 1, map_w, dur);
        pv.label = active_label_;
        have = true;
      }
    } else if (drag_index_ < ivs.size()) {
      const annotation::Interval& orig = ivs[drag_index_];
      if (drag_mode_ == DragMode::Move) {
        const double delta =
            static_cast<double>(drag_cur_col_ - drag_anchor_col_) * dur / map_w;
        const double len = orig.end - orig.start;
        pv.start = std::clamp(orig.start + delta, 0.0, dur - len);
        pv.end = pv.start + len;
      } else if (drag_mode_ == DragMode::ResizeLeft) {
        pv.start = std::clamp(col_to_time(drag_cur_col_, map_w, dur), 0.0,
                              orig.end);
        pv.end = orig.end;
      } else {  // ResizeRight
        pv.start = orig.start;
        pv.end = std::clamp(col_to_time(drag_cur_col_, map_w, dur), orig.start,
                            dur);
      }
      pv.label = orig.label;
      have = true;
    }
    if (have) {
      int c0, c1;
      block_cols(pv, c0, c1);
      const Rect block{r.x + kTierGutterWidth + c0, by, c1 - c0, bh};
      s.fill_rect(block, label_color(*t, pv.label));
      outline(s, Rect{block.x - 1, block.y - 1, block.width + 2,
                      block.height + 2},
              colors::black);
    }
  }

  // Playhead.
  if (cursor_sec_ >= 0.0 && map_w > 0 && dur > 0.0) {
    const int px = r.x + kTierGutterWidth + time_to_col(cursor_sec_, map_w, dur);
    if (px >= r.x + kTierGutterWidth && px < r.right()) {
      s.fill_rect(Rect{px, r.y, 1, r.height}, colors::red);
    }
  }
}

}  // namespace gui
}  // namespace oa