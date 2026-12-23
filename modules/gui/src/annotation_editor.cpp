#include "oa/gui/annotation_editor.hpp"

#include "oa/gui/font.hpp"
#include "oa/gui/help_overlay.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace oa {
namespace gui {

// The help strip is sized to cover the editor's status line exactly while
// shown; pin the equality here (editor → widget is the legal direction —
// the overlay must not know about the editor, TASK-340) so a kStatusHeight
// change cannot silently break the overlay's coverage (SPRINT-19 follow-up).
static_assert(kHelpOverlayHeight == AnnotationEditor::kStatusHeight,
              "help strip must cover the editor status line");

namespace {

constexpr std::size_t kNotFound = static_cast<std::size_t>(-1);

/// Bottom strip showing the active tier's labels as color swatches;
/// clicking a swatch (or its text cell) picks it.
class LabelPalette : public Widget {
 public:
  void set_labels(std::vector<std::string> labels) { labels_ = std::move(labels); }
  void set_active(const std::string& label) { active_ = label; }
  void set_on_pick(std::function<void(const std::string&)> cb) {
    on_pick_ = std::move(cb);
  }

  bool handle_message(const Message& msg) override {
    if (msg.type != MessageType::MouseDown || msg.button != 0) return false;
    if (!hit_test(msg.pos)) return false;
    int x = bounds_.x + 4;
    for (std::size_t i = 0; i < labels_.size(); ++i) {
      const int w = item_width(i);
      if (msg.pos.x >= x && msg.pos.x < x + w) {
        if (on_pick_) on_pick_(labels_[i]);
        return true;
      }
      x += w;
    }
    return true;  // inside the strip but past the last item: consumed
  }

  void paint(oa::gui::Surface& s) override {
    const Rect r = bounds_;
    s.fill_rect(r, colors::light_gray);
    int x = r.x + 4;
    for (std::size_t i = 0; i < labels_.size(); ++i) {
      const int sw_y = r.y + (r.height - kSwatch) / 2;
      s.fill_rect(Rect{x, sw_y, kSwatch, kSwatch}, label_palette_color(i));
      if (labels_[i] == active_) {
        const Rect q{x - 1, sw_y - 1, kSwatch + 2, kSwatch + 2};
        s.fill_rect(Rect{q.x, q.y, q.width, 1}, colors::black);
        s.fill_rect(Rect{q.x, q.bottom() - 1, q.width, 1}, colors::black);
        s.fill_rect(Rect{q.x, q.y, 1, q.height}, colors::black);
        s.fill_rect(Rect{q.right() - 1, q.y, 1, q.height}, colors::black);
      }
      font::draw(s, labels_[i],
                 Point{x + kSwatch + 4,
                       r.y + (r.height - font::kCharHeight) / 2},
                 colors::black);
      x += item_width(i);
    }
  }

 private:
  static constexpr int kSwatch = 16;
  static constexpr int kItemGap = 12;
  int item_width(std::size_t i) const {
    return kSwatch + 4 + font::text_width(labels_[i]) + kItemGap;
  }
  std::vector<std::string> labels_;
  std::string active_;
  std::function<void(const std::string&)> on_pick_;
};

}  // namespace

AnnotationEditor::AnnotationEditor(annotation::Document* doc) {
  wave_ = static_cast<WaveformView*>(add(std::make_unique<WaveformView>()));
  LabelPalette* pal = new LabelPalette();
  pal->set_on_pick([this](const std::string& label) { set_active_label(label); });
  palette_ = add(std::unique_ptr<Widget>(pal));
  set_document(doc);
}

void AnnotationEditor::set_document(annotation::Document* doc) {
  doc_ = doc;
  active_tier_ = 0;
  selected_index_ = kNoSelection;
  active_label_.clear();
  playing_ = false;
  cursor_sec_ = -1.0;
  undo_stack_.clear();  // no cross-document stacks
  redo_stack_.clear();
  dirty_ = false;
  close_pending_ = false;
  rebuild();
  sync_cursor();
}

void AnnotationEditor::refresh() { rebuild(); }

void AnnotationEditor::set_waveform(const oa::AudioBuffer* w) {
  if (wave_) wave_->set_waveform(w);
}

void AnnotationEditor::rebuild() {
  // Drop old lanes (wave + palette stay); reverse order keeps indices sane.
  for (std::size_t i = child_count(); i > 0; --i) {
    Widget* c = child(i - 1);
    if (c == wave_ || c == palette_) continue;
    remove(i - 1);
  }
  lanes_.clear();
  if (doc_) {
    for (const auto& t : doc_->tiers()) {
      auto lane = std::make_unique<TierLane>(doc_, t.name);
      TierLane* raw = lane.get();
      lane->set_on_commit([this](const EditRecord& rec) { push_undo(rec); });
      lane->set_on_edit([this] {
        if (on_changed_) on_changed_();
      });
      lane->set_on_selection([this](std::size_t idx) {
        selected_index_ = idx;
        push_selection();
      });
      lane->set_on_gutter_click([this, raw] {
        for (std::size_t i = 0; i < lanes_.size(); ++i) {
          if (lanes_[i] == raw) {
            active_tier_ = i;
            sync_active_tier();
            return;
          }
        }
      });
      add(std::move(lane));
      lanes_.push_back(raw);
    }
  }
  if (active_tier_ >= lanes_.size()) {
    active_tier_ = lanes_.empty() ? 0 : lanes_.size() - 1;
  }
  // Validate the selection against the (possibly new) active tier.
  const annotation::Tier* t = active_tier();
  if (!t || selected_index_ >= t->intervals.size()) {
    selected_index_ = kNoSelection;
  }
  sync_active_tier();
  relayout();
}

const annotation::Tier* AnnotationEditor::active_tier() const {
  if (!doc_ || active_tier_ >= doc_->tier_count()) return nullptr;
  return &doc_->tiers()[active_tier_];
}

std::string AnnotationEditor::active_tier_name() const {
  const annotation::Tier* t = active_tier();
  return t ? t->name : std::string();
}

void AnnotationEditor::sync_active_tier() {
  for (std::size_t i = 0; i < lanes_.size(); ++i) {
    lanes_[i]->set_active(i == active_tier_);
  }
  // Label fallback: keep a label the active tier knows, else its first.
  const annotation::Tier* t = active_tier();
  if (t && !t->labels.labels.empty()) {
    bool known = false;
    for (const auto& l : t->labels.labels) known = known || (l == active_label_);
    if (!known) active_label_ = t->labels.labels.front();
  }
  for (std::size_t i = 0; i < lanes_.size(); ++i) {
    lanes_[i]->set_active_label(active_label_);
  }
  if (auto* pal = static_cast<LabelPalette*>(palette_)) {
    pal->set_labels(t ? t->labels.labels : std::vector<std::string>{});
    pal->set_active(active_label_);
  }
}

void AnnotationEditor::push_selection() {
  for (std::size_t i = 0; i < lanes_.size(); ++i) {
    lanes_[i]->set_selected_index(i == active_tier_ ? selected_index_
                                                    : TierLane::kNoSelection);
  }
}

void AnnotationEditor::sync_cursor() {
  for (auto* lane : lanes_) lane->set_cursor_sec(cursor_sec_);
  if (wave_ && doc_ && doc_->audio().sample_rate > 0) {
    wave_->set_cursor_frame(cursor_sec_ >= 0.0
                                ? static_cast<int>(cursor_sec_ *
                                                   doc_->audio().sample_rate)
                                : -1);
  }
}

void AnnotationEditor::set_cursor_sec(double sec) {
  cursor_sec_ = sec;
  sync_cursor();
}

void AnnotationEditor::set_active_label(std::string label) {
  active_label_ = std::move(label);
  sync_active_tier();  // also applies the LabelSet fallback + repaint state
}

bool AnnotationEditor::any_dragging() const {
  for (const auto* lane : lanes_) {
    if (lane->dragging()) return true;
  }
  return false;
}

bool AnnotationEditor::handle_message(const Message& msg) {
  // While a lane drag is in flight, mouse messages must reach the
  // capturing lane first — no key/transport/wave shortcuts.
  if (!any_dragging()) {
    if (msg.type == MessageType::KeyDown) {
      if (handle_key(msg)) return true;
    } else if (msg.type == MessageType::Timer) {
      if (handle_timer(msg)) return true;
    } else if (msg.type == MessageType::MouseDown && msg.button == 0) {
      // Click in the wave strip = move the playhead.
      const double dur = doc_ ? doc_->audio().duration_sec : 0.0;
      if (dur > 0.0 && msg.pos.y >= bounds_.y && msg.pos.y < wave_bottom_) {
        const int map_w = bounds_.width - kTierGutterWidth;
        const int col = std::clamp(msg.pos.x - bounds_.x - kTierGutterWidth,
                                   0, std::max(0, map_w - 1));
        set_cursor_sec(col_to_time(col, map_w, dur));
        return true;
      }
    }
  }
  return Container::handle_message(msg);
}

bool AnnotationEditor::handle_key(const Message& msg) {
  if (!doc_ || doc_->tier_count() == 0) return false;
  if (msg.key == keys::kTab) {
    active_tier_ = (active_tier_ + 1) % doc_->tier_count();
    selected_index_ = kNoSelection;  // selection is per-tier
    sync_active_tier();
    push_selection();
    return true;
  }
  if (msg.key >= '1' && msg.key <= '9') {
    const annotation::Tier* t = active_tier();
    if (!t) return false;
    const int n = msg.key - '1';
    if (n >= static_cast<int>(t->labels.labels.size())) return true;  // no-op
    set_active_label(t->labels.labels[n]);
    return true;
  }
  if (msg.key == keys::kDelete || msg.key == keys::kBackspace) {
    const annotation::Tier* t = active_tier();
    if (!t || selected_index_ == kNoSelection ||
        selected_index_ >= t->intervals.size()) {
      return false;
    }
    EditRecord rec;
    rec.kind = EditRecord::Kind::Remove;
    rec.tier_name = t->name;
    rec.index = selected_index_;
    rec.before = t->intervals[selected_index_];
    doc_->remove_interval(t->name, selected_index_);
    push_undo(rec);
    selected_index_ = kNoSelection;
    push_selection();
    if (on_changed_) on_changed_();
    return true;
  }
  if (msg.key == keys::kCtrlZ) return undo();
  if (msg.key == keys::kCtrlY) return redo();
  if (msg.key == keys::kCtrlS) {
    if (!on_save_) return false;
    if (on_save_()) {
      dirty_ = false;
      close_pending_ = false;
    }
    return true;  // the key was handled whether or not the save succeeded
  }
  if (msg.key == keys::kSpace) {
    playing_ = !playing_;
    return true;
  }
  return false;
}

bool AnnotationEditor::handle_timer(const Message& msg) {
  (void)msg;
  if (!playing_ || !doc_) return false;
  const double dur = doc_->audio().duration_sec;
  if (!(dur > 0.0)) return false;
  if (cursor_sec_ < 0.0) cursor_sec_ = 0.0;  // start from the top when hidden
  cursor_sec_ += kPlayStepSec;
  if (cursor_sec_ >= dur) cursor_sec_ = 0.0;  // loop at the end
  sync_cursor();
  return true;
}

std::string AnnotationEditor::status_text() const {
  std::string s = "tier ";
  const std::string tname = active_tier_name();
  s += tname.empty() ? std::string("-") : tname;
  s += " | sel ";
  const annotation::Tier* t = active_tier();
  if (t && selected_index_ != kNoSelection &&
      selected_index_ < t->intervals.size()) {
    const annotation::Interval& iv = t->intervals[selected_index_];
    char b[96];
    std::snprintf(b, sizeof(b), "%zu/%zu '%s' [%.2f-%.2f)",
                  selected_index_ + 1, t->intervals.size(), iv.label.c_str(),
                  iv.start, iv.end);
    s += b;
  } else {
    s += "-";
  }
  s += " | label ";
  s += active_label_.empty() ? std::string("-") : active_label_;
  if (playing_) s += " | play";
  if (close_pending_) {
    s += " | UNSAVED CHANGES - Ctrl+S saves";
    if (!save_hint_.empty()) s += " to '" + save_hint_ + "'";
    s += ", close again discards";
  } else {
    if (dirty_) s += " | *";
    if (!save_hint_.empty()) s += " | save: '" + save_hint_ + "'";
  }
  return s;
}

// -- undo/redo command stacks ------------------------------------------------

void AnnotationEditor::push_undo(const EditRecord& rec) {
  // A new committed edit invalidates the redo tail (standard semantics).
  redo_stack_.clear();
  dirty_ = true;
  if (undo_stack_.size() >= kMaxUndoDepth) undo_stack_.erase(undo_stack_.begin());
  undo_stack_.push_back(rec);
}

std::size_t AnnotationEditor::find_index(const annotation::Document& doc,
                                         const std::string& tier,
                                         const annotation::Interval& iv) {
  const auto& ivs = doc.intervals(tier);
  for (std::size_t i = 0; i < ivs.size(); ++i) {
    if (ivs[i].start == iv.start && ivs[i].end == iv.end &&
        ivs[i].label == iv.label) {
      return i;
    }
  }
  return static_cast<std::size_t>(-1);
}

bool AnnotationEditor::apply_undo(const EditRecord& rec) {
  if (!doc_) return false;
  switch (rec.kind) {
    case EditRecord::Kind::Create: {
      const std::size_t i = find_index(*doc_, rec.tier_name, rec.after);
      if (i == kNotFound) return false;
      return doc_->remove_interval(rec.tier_name, i);
    }
    case EditRecord::Kind::Remove:
      return doc_->add_interval(rec.tier_name, rec.before).ok();
    case EditRecord::Kind::Move:
    case EditRecord::Kind::Resize: {
      const std::size_t i = find_index(*doc_, rec.tier_name, rec.after);
      if (i == kNotFound) return false;
      doc_->remove_interval(rec.tier_name, i);
      return doc_->add_interval(rec.tier_name, rec.before).ok();
    }
  }
  return false;
}

bool AnnotationEditor::apply_redo(const EditRecord& rec) {
  if (!doc_) return false;
  switch (rec.kind) {
    case EditRecord::Kind::Create: {
      if (find_index(*doc_, rec.tier_name, rec.after) != kNotFound) return false;
      return doc_->add_interval(rec.tier_name, rec.after).ok();
    }
    case EditRecord::Kind::Remove: {
      const std::size_t i = find_index(*doc_, rec.tier_name, rec.before);
      if (i == kNotFound) return false;
      return doc_->remove_interval(rec.tier_name, i);
    }
    case EditRecord::Kind::Move:
    case EditRecord::Kind::Resize: {
      const std::size_t i = find_index(*doc_, rec.tier_name, rec.before);
      if (i == kNotFound) return false;
      doc_->remove_interval(rec.tier_name, i);
      return doc_->add_interval(rec.tier_name, rec.after).ok();
    }
  }
  return false;
}

bool AnnotationEditor::undo() {
  if (undo_stack_.empty()) return false;
  const EditRecord rec = undo_stack_.back();
  undo_stack_.pop_back();
  if (!apply_undo(rec)) return false;  // stale record: consumed, nothing to do
  redo_stack_.push_back(rec);
  dirty_ = true;
  selected_index_ = kNoSelection;  // indices shift; drop the selection
  push_selection();
  if (on_changed_) on_changed_();
  return true;
}

bool AnnotationEditor::redo() {
  if (redo_stack_.empty()) return false;
  const EditRecord rec = redo_stack_.back();
  redo_stack_.pop_back();
  if (!apply_redo(rec)) return false;
  undo_stack_.push_back(rec);
  dirty_ = true;
  selected_index_ = kNoSelection;
  push_selection();
  if (on_changed_) on_changed_();
  return true;
}

Widget* AnnotationEditor::add(std::unique_ptr<Widget> w) {
  Widget* raw = Container::add(std::move(w));
  relayout();
  return raw;
}

void AnnotationEditor::set_bounds(const Rect& r) {
  Widget::set_bounds(r);
  relayout();
}

void AnnotationEditor::move_by(const Point& d) {
  Widget::move_by(d);
  relayout();
}

void AnnotationEditor::relayout() {
  const Rect r = bounds_;
  int wave_h = r.height / 3;
  if (wave_h < 16) wave_h = 16;
  if (wave_h > r.height) wave_h = r.height;
  int lane_area = r.height - wave_h - kPaletteHeight - kStatusHeight;
  if (lane_area < 0) lane_area = 0;

  if (wave_) wave_->set_bounds(Rect{r.x, r.y, r.width, wave_h});
  wave_bottom_ = r.y + wave_h;

  const int n = static_cast<int>(lanes_.size());
  const int lane_h = n > 0 ? lane_area / n : 0;
  for (int i = 0; i < n; ++i) {
    int h = (i == n - 1) ? lane_area - lane_h * (n - 1) : lane_h;
    if (h < 0) h = 0;
    lanes_[i]->set_bounds(Rect{r.x, wave_bottom_ + i * lane_h, r.width, h});
  }
  if (palette_) {
    palette_->set_bounds(Rect{r.x, r.bottom() - kStatusHeight - kPaletteHeight,
                              r.width, kPaletteHeight});
  }
}

void AnnotationEditor::paint(oa::gui::Surface& s) {
  const Rect r = bounds_;
  if (r.height < kStatusHeight) return;
  // paint_tree() never clears the surface, so every strip paints its own
  // background — WaveformView is an overlay widget and does not clear its
  // bounds, which would ghost the playhead line once per repaint.
  if (wave_) s.fill_rect(wave_->bounds(), colors::black);
  const Rect strip{r.x, r.bottom() - kStatusHeight, r.width, kStatusHeight};
  s.fill_rect(strip, colors::light_gray);
  font::draw(s, status_text(),
             Point{r.x + 4, strip.y + (kStatusHeight - font::kCharHeight) / 2},
             colors::black);
}

}  // namespace gui
}  // namespace oa