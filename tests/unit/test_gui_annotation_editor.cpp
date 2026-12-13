// Unit tests for the TASK-005 annotation editor: oa::gui TierLane +
// AnnotationEditor over an oa::annotation::Document. Everything is
// headless — injected Messages + RasterSurface pixel assertions, so the
// exact geometry (450x360 editor, 50px gutter, 100 px/s at duration 4.0)
// is pinned by color checks. Style mirrors the other tests: hand-rolled
// CHECK, no framework.

#include <oa/core/core.hpp>
#include <oa/gui/gui.hpp>

#include <iostream>
#include <memory>
#include <string>
#include <vector>

static int g_failures = 0;

// Variadic so conditions may contain braced-init commas (Point{1, 2} & co).
#define CHECK(...)                                                                                  \
  do {                                                                                              \
    if (!(__VA_ARGS__)) {                                                                           \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #__VA_ARGS__ << std::endl;      \
      ++g_failures;                                                                                 \
    }                                                                                               \
  } while (0)

namespace colors = oa::gui::colors;
namespace keys = oa::gui::keys;

namespace {

using oa::annotation::Document;
using oa::annotation::Interval;
using oa::annotation::Tier;
using oa::annotation::TierKind;
using oa::gui::AnnotationEditor;
using oa::gui::App;
using oa::gui::Color;
using oa::gui::Container;
using oa::gui::Label;
using oa::gui::Message;
using oa::gui::MessageType;
using oa::gui::Point;
using oa::gui::RasterSurface;
using oa::gui::Rect;
using oa::gui::TierLane;

constexpr int kW = 450;
constexpr int kH = 360;
// Layout at 450x360: wave 0..120, lanes 120..320 (2x100), palette
// 320..344, status 344..360. Gutter 50 → time axis 400px wide;
// duration 4.0s → 100 px/s, so x(t) = 50 + 100*t.

/// Two-tier fixture: events {speech, noise, dog} + speaker {spkA, spkB},
/// 16 kHz, 4.0 s long.
Document make_doc() {
  Document doc;
  doc.audio().path = "test.wav";
  doc.audio().sample_rate = 16000;
  doc.audio().duration_sec = 4.0;
  Tier events;
  events.name = "events";
  events.kind = TierKind::Span;
  events.labels.labels = {"speech", "noise", "dog"};
  doc.add_tier(std::move(events));
  Tier speaker;
  speaker.name = "speaker";
  speaker.kind = TierKind::Speaker;
  speaker.labels.labels = {"spkA", "spkB"};
  doc.add_tier(std::move(speaker));
  return doc;
}

void add_iv(Document& doc, const std::string& tier, double s, double e,
            const std::string& label) {
  Interval iv;
  iv.start = s;
  iv.end = e;
  iv.label = label;
  if (!doc.add_interval(tier, iv).ok()) std::cerr << "fixture add failed\n";
}

/// Editor wired to `doc` at the test geometry.
std::unique_ptr<AnnotationEditor> make_editor(Document* doc) {
  auto ed = std::make_unique<AnnotationEditor>(doc);
  ed->set_bounds(Rect{0, 0, kW, kH});
  return ed;
}

Message mouse(MessageType t, int x, int y) {
  Message m;
  m.type = t;
  m.pos = Point{x, y};
  return m;
}

Message key(int code, int x = 200, int y = 170) {
  Message m;
  m.type = MessageType::KeyDown;
  m.key = code;
  m.pos = Point{x, y};
  return m;
}

bool any_pixel(const RasterSurface& s, const Rect& region, Color c) {
  for (int y = region.y; y < region.bottom(); ++y) {
    for (int x = region.x; x < region.right(); ++x) {
      if (s.pixel_at(Point{x, y}) == c) return true;
    }
  }
  return false;
}

}  // namespace

int main() {
  // --- dirty tracking + in-session save + close handshake (SPRINT-15) ---
  {
    auto docp = std::make_unique<Document>();
    *docp = make_doc();
    auto ed = make_editor(docp.get());
    CHECK(!ed->dirty());

    // A committed edit dirties; undo and redo dirty again (content differs
    // from the last save either way).
    ed->handle_message(mouse(MessageType::MouseDown, 150, 170));
    ed->handle_message(mouse(MessageType::MouseMove, 250, 170));
    ed->handle_message(mouse(MessageType::MouseUp, 250, 170));
    CHECK(ed->dirty());
    CHECK(ed->handle_message(key(keys::kCtrlZ)));
    CHECK(ed->dirty());
    CHECK(ed->handle_message(key(keys::kCtrlY)));
    CHECK(ed->dirty());

    // Ctrl+S runs the host save callback and clears the flag; a failed
    // save keeps it.
    int saves = 0;
    ed->set_on_save([&] { ++saves; return true; });
    CHECK(ed->handle_message(key(keys::kCtrlS)));
    CHECK(saves == 1);
    CHECK(!ed->dirty());
    CHECK(!ed->close_pending());

    ed->set_on_save([&] { ++saves; return false; });
    // A real drag-commit dirties again (a bare click selects, not edits).
    ed->handle_message(mouse(MessageType::MouseDown, 300, 170));
    ed->handle_message(mouse(MessageType::MouseMove, 350, 170));
    ed->handle_message(mouse(MessageType::MouseUp, 350, 170));
    CHECK(ed->dirty());
    CHECK(ed->handle_message(key(keys::kCtrlS)));
    CHECK(saves == 2);
    CHECK(ed->dirty());  // failed save keeps the flag

    // Close handshake: first close while dirty is deferred and flagged;
    // the second goes through (the status line renders the UNSAVED hint
    // while pending — private status_text, verified by inspection). The
    // pending flag clears on save (above) and on set_document.
    CHECK(!ed->close_pending());
    ed->flag_close_requested();
    CHECK(ed->close_pending());
    ed->clear_close_pending();
    CHECK(!ed->close_pending());

    // The App-level quit guard the window backend consults: blocked while
    // dirty and not yet flagged, through once flagged or once saved.
    auto docp2 = std::make_unique<Document>();
    *docp2 = make_doc();
    auto ed2 = make_editor(docp2.get());
    App app(std::make_unique<AnnotationEditor>(docp2.get()));
    auto* root_ed = static_cast<AnnotationEditor*>(app.root());
    root_ed->set_bounds(Rect{0, 0, kW, kH});  // App does not lay out by itself
    root_ed->set_on_save([&docp2] { docp2->remove_interval("events", 0); return true; });
    app.set_quit_guard([&root_ed] {
      if (!root_ed->dirty() || root_ed->close_pending()) return false;
      root_ed->flag_close_requested();
      return true;
    });
    CHECK(!app.quit_blocked());  // clean document closes freely

    // Dirty it: drag-create then dirty.
    root_ed->handle_message(mouse(MessageType::MouseDown, 150, 170));
    root_ed->handle_message(mouse(MessageType::MouseMove, 250, 170));
    root_ed->handle_message(mouse(MessageType::MouseUp, 250, 170));
    CHECK(app.quit_blocked());      // first close defers...
    CHECK(root_ed->close_pending());
    CHECK(!app.quit_blocked());     // ...the second goes through
    root_ed->clear_close_pending();
    CHECK(app.quit_blocked());      // still dirty again after re-flagging
    CHECK(root_ed->handle_message(key(keys::kCtrlS)));
    CHECK(!app.quit_blocked());     // saved: closes freely

    auto docp3 = std::make_unique<Document>();
    *docp3 = make_doc();
    ed2->set_document(docp3.get());
    CHECK(!ed2->dirty());
    CHECK(!ed2->close_pending());
  }

  // --- time ↔ column mapping helpers ---
  {
    using oa::gui::col_to_time;
    using oa::gui::time_to_col;
    CHECK(time_to_col(0.0, 400, 4.0) == 0);
    CHECK(time_to_col(1.0, 400, 4.0) == 100);
    CHECK(time_to_col(-1.0, 400, 4.0) == 0);   // clamp low
    CHECK(time_to_col(5.0, 400, 4.0) == 399);  // clamp high
    CHECK(time_to_col(1.0, 0, 4.0) == 0);      // degenerate width
    CHECK(time_to_col(1.0, 400, 0.0) == 0);    // unknown duration
    CHECK(col_to_time(0, 400, 4.0) == 0.0);
    CHECK(col_to_time(100, 400, 4.0) == 1.0);
    CHECK(col_to_time(400, 400, 4.0) == 4.0);  // right edge = duration
    CHECK(col_to_time(-5, 400, 4.0) == 0.0);
    // Round trip on the exact binary grid (multiples of 1/4 s): col/100
    // is exact there, so col → t → col is lossless. (Arbitrary cols can
    // truncate — the mapping is intentionally a truncation.)
    for (int col = 0; col < 400; col += 25) {
      CHECK(time_to_col(col_to_time(col, 400, 4.0), 400, 4.0) == col);
    }
  }

  // --- layout: wave / lanes / palette strips ---
  {
    Document doc = make_doc();
    auto ed = make_editor(&doc);
    CHECK(ed->lane_count() == 2);
    CHECK(ed->waveform()->bounds() == Rect{0, 0, kW, 120});
    CHECK(ed->lane(0)->bounds() == Rect{0, 120, kW, 100});
    CHECK(ed->lane(1)->bounds() == Rect{0, 220, kW, 100});
    CHECK(ed->lane(2) == nullptr);
    CHECK(ed->palette()->bounds() == Rect{0, 320, kW, 24});
    CHECK(ed->active_tier_index() == 0);
    CHECK(ed->active_tier_name() == "events");
    // Default label = first of the active tier's LabelSet.
    CHECK(ed->active_label() == "speech");
    // Lane 0 is active, lane 1 is not.
    CHECK(ed->lane(0)->active() && !ed->lane(1)->active());
    // Both lanes carry the active label for drag-create.
    CHECK(ed->lane(0)->active_label() == "speech");
    CHECK(ed->lane(1)->active_label() == "speech");
  }

  // --- lane painting: blocks, gutter, active stripe, label text ---
  {
    Document doc = make_doc();
    add_iv(doc, "events", 1.0, 2.0, "speech");
    auto ed = make_editor(&doc);
    RasterSurface s(kW, kH);
    ed->paint_tree(s);

    // Interval [1,2) "speech" → block x∈[150,250), y∈[122,218): blue.
    CHECK(s.pixel_at(Point{200, 170}) == colors::blue);
    CHECK(s.pixel_at(Point{150, 130}) == colors::blue);
    CHECK(s.pixel_at(Point{249, 210}) == colors::blue);
    // One pixel outside: body white.
    CHECK(s.pixel_at(Point{149, 170}) == colors::white);
    CHECK(s.pixel_at(Point{250, 170}) == colors::white);
    // Gutter vs body (y=130 clears the tier-name text row).
    CHECK(s.pixel_at(Point{10, 130}) == colors::light_gray);
    // Active stripe (lane 0): 2px blue at the very left; lane 1 plain.
    CHECK(s.pixel_at(Point{0, 170}) == colors::blue);
    CHECK(s.pixel_at(Point{1, 170}) == colors::blue);
    CHECK(s.pixel_at(Point{3, 170}) == colors::light_gray);
    CHECK(s.pixel_at(Point{0, 270}) == colors::light_gray);
    // Tier names: active "events" in blue, inactive "speaker" in black.
    CHECK(any_pixel(s, Rect{6, 160, 42, 20}, colors::blue));
    CHECK(any_pixel(s, Rect{6, 260, 42, 20}, colors::black));
    // Interval label text painted inside the block (black on blue).
    CHECK(any_pixel(s, Rect{153, 163, 35, 13}, colors::black));
    // Status strip backdrop (right edge — clear of the status text).
    CHECK(s.pixel_at(Point{440, 350}) == colors::light_gray);
  }

  // --- point intervals render as 1px ticks and move ---
  {
    Document doc;
    doc.audio().duration_sec = 4.0;
    doc.audio().sample_rate = 16000;
    Tier marks;
    marks.name = "marks";
    marks.kind = TierKind::Point;
    marks.labels.labels = {"miss", "hit"};
    doc.add_tier(std::move(marks));
    add_iv(doc, "marks", 2.0, 2.0, "hit");
    auto ed = make_editor(&doc);
    RasterSurface s(kW, kH);
    ed->paint_tree(s);
    // Tick at t=2.0 → x=250, 1px wide, label color = palette[1] = green.
    CHECK(s.pixel_at(Point{250, 130}) == colors::green);
    CHECK(s.pixel_at(Point{249, 130}) == colors::white);
    CHECK(s.pixel_at(Point{251, 130}) == colors::white);
    // Click exactly on the tick → move drag; drag +25px = +0.25s.
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 250, 200)));
    CHECK(ed->lane(0)->dragging());
    CHECK(ed->handle_message(mouse(MessageType::MouseMove, 275, 200)));
    CHECK(ed->handle_message(mouse(MessageType::MouseUp, 275, 200)));
    CHECK(!ed->lane(0)->dragging());
    const auto& ivs = doc.intervals("marks");
    CHECK(ivs.size() == 1);
    CHECK(ivs[0].start == 2.25 && ivs[0].end == 2.25);
    CHECK(ed->selected_index() == 0);
  }

  // --- selection outline ---
  {
    Document doc = make_doc();
    add_iv(doc, "events", 1.0, 2.0, "speech");
    auto ed = make_editor(&doc);
    ed->lane(0)->set_selected_index(0);
    RasterSurface s(kW, kH);
    ed->paint_tree(s);
    // Block {150,122,100,96} → outline one px outside on every side.
    CHECK(s.pixel_at(Point{149, 170}) == colors::black);  // left
    CHECK(s.pixel_at(Point{250, 170}) == colors::black);  // right
    CHECK(s.pixel_at(Point{200, 121}) == colors::black);  // top
    CHECK(s.pixel_at(Point{200, 218}) == colors::black);  // bottom
    // No selection → no outline.
    auto ed2 = make_editor(&doc);
    RasterSurface s2(kW, kH);
    ed2->paint_tree(s2);
    CHECK(s2.pixel_at(Point{149, 170}) == colors::white);
  }

  // --- drag-create on empty space ---
  {
    Document doc = make_doc();
    auto ed = make_editor(&doc);
    int changed = 0;
    ed->set_on_changed([&] { ++changed; });

    // Drag columns 250..299 (t 2.5 → 3.0) at the active label.
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 300, 170)));
    CHECK(ed->lane(0)->dragging());
    CHECK(ed->handle_message(mouse(MessageType::MouseMove, 349, 170)));
    CHECK(ed->handle_message(mouse(MessageType::MouseUp, 349, 170)));
    CHECK(!ed->lane(0)->dragging());
    const auto& ivs = doc.intervals("events");
    CHECK(ivs.size() == 1);
    CHECK(ivs[0].start == 2.5 && ivs[0].end == 3.0);
    CHECK(ivs[0].label == "speech");
    CHECK(changed == 1);
    CHECK(ed->selected_index() == 0);

    // Backwards drag (right → left) creates the same span.
    Document doc2 = make_doc();
    auto ed2 = make_editor(&doc2);
    CHECK(ed2->handle_message(mouse(MessageType::MouseDown, 349, 170)));
    CHECK(ed2->handle_message(mouse(MessageType::MouseMove, 300, 170)));
    CHECK(ed2->handle_message(mouse(MessageType::MouseUp, 300, 170)));
    CHECK(doc2.intervals("events").size() == 1);
    CHECK(doc2.intervals("events")[0].start == 2.5);
    CHECK(doc2.intervals("events")[0].end == 3.0);

    // Pure click (no drag) creates nothing.
    Document doc3 = make_doc();
    auto ed3 = make_editor(&doc3);
    int changed3 = 0;
    ed3->set_on_changed([&] { ++changed3; });
    CHECK(ed3->handle_message(mouse(MessageType::MouseDown, 300, 170)));
    CHECK(ed3->handle_message(mouse(MessageType::MouseUp, 300, 170)));
    CHECK(doc3.intervals("events").empty());
    CHECK(changed3 == 0);
  }

  // --- drag-move (with clamping at 0) ---
  {
    Document doc = make_doc();
    add_iv(doc, "events", 1.0, 2.0, "speech");
    auto ed = make_editor(&doc);
    int changed = 0;
    ed->set_on_changed([&] { ++changed; });

    // Press inside (col 150, t=1.5), drag +50px = +0.5s.
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 200, 170)));
    CHECK(ed->selected_index() == 0);  // selection on press
    CHECK(ed->handle_message(mouse(MessageType::MouseMove, 250, 170)));
    CHECK(ed->handle_message(mouse(MessageType::MouseUp, 250, 170)));
    const auto& ivs = doc.intervals("events");
    CHECK(ivs.size() == 1);
    CHECK(ivs[0].start == 1.5 && ivs[0].end == 2.5);
    CHECK(ivs[0].label == "speech");  // label preserved
    CHECK(changed == 1);
    CHECK(ed->selected_index() == 0);  // still selected after re-sort

    // Drag far left → clamped to 0. Press at the body center (col 200):
    // the edges of [1.5,2.5) sit at cols 150/250.
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 250, 170)));
    CHECK(ed->handle_message(mouse(MessageType::MouseMove, 0, 170)));
    CHECK(ed->handle_message(mouse(MessageType::MouseUp, 0, 170)));
    CHECK(doc.intervals("events")[0].start == 0.0);
    CHECK(doc.intervals("events")[0].end == 1.0);
    CHECK(changed == 2);
  }

  // --- edge resize (right, then left) ---
  {
    Document doc = make_doc();
    add_iv(doc, "events", 1.0, 2.0, "speech");
    auto ed = make_editor(&doc);
    int changed = 0;
    ed->set_on_changed([&] { ++changed; });

    // Right edge at col 200 (x=250); drag to col 225 → end = 2.25.
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 250, 170)));
    CHECK(ed->handle_message(mouse(MessageType::MouseMove, 275, 170)));
    CHECK(ed->handle_message(mouse(MessageType::MouseUp, 275, 170)));
    const auto& ivs = doc.intervals("events");
    CHECK(ivs.size() == 1);
    CHECK(ivs[0].start == 1.0 && ivs[0].end == 2.25);
    CHECK(changed == 1);
    CHECK(ed->selected_index() == 0);

    // Left edge resize on a fresh interval: [1,2) → [0.75, 2).
    Document doc2 = make_doc();
    add_iv(doc2, "events", 1.0, 2.0, "speech");
    auto ed2 = make_editor(&doc2);
    CHECK(ed2->handle_message(mouse(MessageType::MouseDown, 150, 170)));
    CHECK(ed2->handle_message(mouse(MessageType::MouseMove, 125, 170)));
    CHECK(ed2->handle_message(mouse(MessageType::MouseUp, 125, 170)));
    CHECK(doc2.intervals("events")[0].start == 0.75);
    CHECK(doc2.intervals("events")[0].end == 2.0);
  }

  // --- plain click selects without editing ---
  {
    Document doc = make_doc();
    add_iv(doc, "events", 1.0, 2.0, "speech");
    auto ed = make_editor(&doc);
    int changed = 0;
    ed->set_on_changed([&] { ++changed; });
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 200, 170)));
    CHECK(ed->handle_message(mouse(MessageType::MouseUp, 200, 170)));
    CHECK(ed->selected_index() == 0);
    CHECK(doc.intervals("events").size() == 1);
    CHECK(changed == 0);  // zero-delta move = no-op, no edit fired
  }

  // --- gutter click activates the tier; Tab cycles ---
  {
    Document doc = make_doc();
    auto ed = make_editor(&doc);
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 10, 270)));
    CHECK(ed->active_tier_index() == 1);
    CHECK(ed->active_tier_name() == "speaker");
    // Label falls back to the new tier's first label.
    CHECK(ed->active_label() == "spkA");
    CHECK(ed->lane(1)->active() && !ed->lane(0)->active());

    // Tab wraps around; selection clears on tier switch.
    add_iv(doc, "events", 1.0, 2.0, "speech");
    ed->set_active_label("speech");
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 10, 170)));  // back to tier 0
    CHECK(ed->active_tier_index() == 0);
    add_iv(doc, "speaker", 0.0, 1.0, "spkA");
    CHECK(ed->handle_message(key(keys::kTab)));
    CHECK(ed->active_tier_index() == 1);
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 100, 270)));
    CHECK(ed->handle_message(mouse(MessageType::MouseUp, 100, 270)));
    CHECK(ed->selected_index() == 0);
    CHECK(ed->handle_message(key(keys::kTab)));
    CHECK(ed->active_tier_index() == 0);
    CHECK(ed->selected_index() == AnnotationEditor::kNoSelection);
    CHECK(ed->handle_message(key(keys::kTab)));
    CHECK(ed->active_tier_index() == 1);
  }

  // --- number keys pick labels; created intervals use the color ---
  {
    Document doc = make_doc();
    auto ed = make_editor(&doc);
    CHECK(ed->handle_message(key('3')));  // 3rd label
    CHECK(ed->active_label() == "dog");
    CHECK(ed->lane(0)->active_label() == "dog");
    // Out-of-range digit: consumed, no change.
    CHECK(ed->handle_message(key('9')));
    CHECK(ed->active_label() == "dog");

    // Create [0.5, 1.0) labeled "dog" → palette[2] = red.
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 100, 170)));
    CHECK(ed->handle_message(mouse(MessageType::MouseMove, 149, 170)));
    CHECK(ed->handle_message(mouse(MessageType::MouseUp, 149, 170)));
    const auto& ivs = doc.intervals("events");
    CHECK(ivs.size() == 1);
    CHECK(ivs[0].start == 0.5 && ivs[0].end == 1.0 && ivs[0].label == "dog");
    RasterSurface s(kW, kH);
    ed->paint_tree(s);
    CHECK(s.pixel_at(Point{120, 170}) == colors::red);
  }

  // --- palette swatch click picks the label ---
  {
    Document doc = make_doc();
    auto ed = make_editor(&doc);
    // Items: speech [4,71), noise [71,132), dog [132,181) at y 320..344.
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 80, 332)));
    CHECK(ed->active_label() == "noise");
    RasterSurface s(kW, kH);
    ed->paint_tree(s);
    // Swatch 0 = blue at x∈[4,20); active swatch 1 (green) outlined black.
    CHECK(s.pixel_at(Point{10, 330}) == colors::blue);
    CHECK(s.pixel_at(Point{78, 330}) == colors::green);
    CHECK(s.pixel_at(Point{70, 330}) == colors::black);   // outline left
    CHECK(s.pixel_at(Point{78, 323}) == colors::black);   // outline top
    // Click past the last item: consumed, label unchanged.
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 300, 332)));
    CHECK(ed->active_label() == "noise");
  }

  // --- Delete removes the selection ---
  {
    Document doc = make_doc();
    add_iv(doc, "events", 1.0, 2.0, "speech");
    add_iv(doc, "events", 2.5, 3.0, "noise");
    auto ed = make_editor(&doc);
    int changed = 0;
    ed->set_on_changed([&] { ++changed; });

    // Select the second interval (col 300 → t=3.0? inside [2.5,3.0)? no —
    // col 280 → t=2.8 ∈ [2.5,3.0) ✓, away from edges).
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 330, 170)));
    CHECK(ed->handle_message(mouse(MessageType::MouseUp, 330, 170)));
    CHECK(ed->selected_index() == 1);
    CHECK(ed->handle_message(key(keys::kDelete)));
    CHECK(doc.intervals("events").size() == 1);
    CHECK(doc.intervals("events")[0].start == 1.0);
    CHECK(changed == 1);
    CHECK(ed->selected_index() == AnnotationEditor::kNoSelection);
    // Delete with no selection: not consumed, no crash.
    CHECK(!ed->handle_message(key(keys::kDelete)));
    // Backspace works too.
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 150, 170)));
    CHECK(ed->handle_message(mouse(MessageType::MouseUp, 150, 170)));
    CHECK(ed->handle_message(key(keys::kBackspace)));
    CHECK(doc.intervals("events").empty());
    CHECK(changed == 2);
  }

  // --- Space transport + Timer ticks + playhead rendering ---
  {
    Document doc = make_doc();
    auto ed = make_editor(&doc);
    CHECK(!ed->playing());
    CHECK(ed->handle_message(key(keys::kSpace)));
    CHECK(ed->playing());

    Message timer;
    timer.type = MessageType::Timer;
    CHECK(ed->handle_message(timer));
    CHECK(ed->cursor_sec() == 0.1);
    // Playhead line on both lanes at t=0.1 → x=60.
    RasterSurface s(kW, kH);
    ed->paint_tree(s);
    CHECK(s.pixel_at(Point{60, 130}) == colors::red);
    CHECK(s.pixel_at(Point{60, 270}) == colors::red);
    CHECK(s.pixel_at(Point{59, 130}) == colors::white);
    // Waveform cursor synced to frames: 0.1s * 16000 = 1600.
    CHECK(ed->waveform()->cursor_frame() == 1600);

    // Stop → Timer does nothing (and goes unconsumed).
    CHECK(ed->handle_message(key(keys::kSpace)));
    CHECK(!ed->playing());
    CHECK(!ed->handle_message(timer));
    CHECK(ed->cursor_sec() == 0.1);

    // Loop at the end: 3.95 + 0.1 ≥ 4.0 → wraps to 0.
    ed->set_cursor_sec(3.95);
    CHECK(ed->handle_message(key(keys::kSpace)));
    CHECK(ed->handle_message(timer));
    CHECK(ed->cursor_sec() == 0.0);
  }

  // --- clicking the wave strip moves the playhead ---
  {
    Document doc = make_doc();
    auto ed = make_editor(&doc);
    // x=250 → col 200 → t=2.0; y=50 is inside the wave strip (0..120).
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 250, 50)));
    CHECK(ed->cursor_sec() == 2.0);
    CHECK(ed->waveform()->cursor_frame() == 32000);
    RasterSurface s(kW, kH);
    ed->paint_tree(s);
    CHECK(s.pixel_at(Point{250, 130}) == colors::red);
    // Gutter column in the strip is also clamped onto the axis.
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 10, 50)));
    CHECK(ed->cursor_sec() == 0.0);
  }

  // --- repaint clears the previous playhead (no ghost lines) ---
  // paint_tree() never clears the surface; the editor must repaint the
  // wave strip background or the cursor ghosts once per Timer tick.
  {
    Document doc = make_doc();
    auto ed = make_editor(&doc);
    oa::AudioBuffer wav(64000, oa::AudioFormat{16000, 1});  // 4.0 s silence
    ed->set_waveform(&wav);
    ed->set_cursor_sec(0.5);  // frame 8000 → col 8000*450/64000 = 56
    RasterSurface s(kW, kH);
    ed->paint_tree(s);
    CHECK(s.pixel_at(Point{56, 10}) == colors::red);
    ed->set_cursor_sec(2.0);  // frame 32000 → col 225
    ed->paint_tree(s);
    CHECK(s.pixel_at(Point{225, 10}) == colors::red);
    CHECK(s.pixel_at(Point{56, 10}) == colors::black);  // old cursor gone
  }

  // --- empty / document-less editor is inert but safe ---
  {
    AnnotationEditor none;
    none.set_bounds(Rect{0, 0, kW, kH});
    CHECK(none.lane_count() == 0);
    CHECK(!none.handle_message(mouse(MessageType::MouseDown, 200, 170)));
    CHECK(!none.handle_message(key(keys::kTab)));
    Message timer;
    timer.type = MessageType::Timer;
    CHECK(!none.handle_message(timer));
    RasterSurface s(kW, kH);
    none.paint_tree(s);  // status text only, no crash
    CHECK(s.pixel_at(Point{440, 350}) == colors::light_gray);

    // A lane whose tier is missing paints an empty lane and ignores input.
    Document doc = make_doc();
    TierLane ghost(&doc, "ghost");
    ghost.set_bounds(Rect{0, 120, kW, 100});
    RasterSurface s2(kW, kH);
    ghost.paint_tree(s2);
    CHECK(s2.pixel_at(Point{200, 170}) == colors::white);
    CHECK(s2.pixel_at(Point{10, 130}) == colors::light_gray);  // clears name text
    CHECK(!ghost.handle_message(mouse(MessageType::MouseDown, 200, 170)));
  }

  // --- refresh() after a tier is added behind the editor's back ---
  {
    Document doc = make_doc();
    auto ed = make_editor(&doc);
    Tier marks;
    marks.name = "marks";
    marks.kind = TierKind::Point;
    doc.add_tier(std::move(marks));
    ed->refresh();
    CHECK(ed->lane_count() == 3);
    CHECK(ed->lane(2)->tier_name() == "marks");
    // 3 lanes share the 200px lane area: 66 + 66 + 68.
    CHECK(ed->lane(0)->bounds() == Rect{0, 120, kW, 66});
    CHECK(ed->lane(1)->bounds() == Rect{0, 186, kW, 66});
    CHECK(ed->lane(2)->bounds() == Rect{0, 252, kW, 68});
    RasterSurface s(kW, kH);
    ed->paint_tree(s);  // no crash, all lanes visible
    CHECK(s.pixel_at(Point{200, 280}) == colors::white);
  }

  // --- programmatic setters stay silent (no on_changed) ---
  {
    Document doc = make_doc();
    auto ed = make_editor(&doc);
    int changed = 0;
    ed->set_on_changed([&] { ++changed; });
    ed->set_active_label("noise");
    ed->set_cursor_sec(1.0);
    ed->set_waveform(nullptr);
    ed->set_document(&doc);  // re-attach same doc
    CHECK(changed == 0);
    CHECK(ed->cursor_sec() == -1.0);  // set_document resets the playhead
  }

  // --- Container::remove (the rebuild primitive) ---
  {
    Container c;
    auto* a = c.add(std::make_unique<Label>("a"));
    auto* b = c.add(std::make_unique<Label>("b"));
    CHECK(c.child_count() == 2);
    CHECK(c.remove(0));
    CHECK(c.child_count() == 1 && c.child(0) == b);
    CHECK(!c.remove(5));
    CHECK(c.remove(0));
    CHECK(c.child_count() == 0);
    (void)a;
  }

  // --- full App integration: injected events drive a real edit ---
  {
    auto docp = std::make_unique<Document>();
    *docp = make_doc();
    auto ed = std::make_unique<AnnotationEditor>(docp.get());
    App app(std::move(ed));
    RasterSurface s(kW, kH);

    app.queue().post(mouse(MessageType::MouseDown, 300, 170));
    app.queue().post(mouse(MessageType::MouseMove, 349, 170));
    app.queue().post(mouse(MessageType::MouseUp, 349, 170));
    CHECK(app.run(s) == false);
    CHECK(docp->intervals("events").size() == 1);
    CHECK(docp->intervals("events")[0].start == 2.5);
    CHECK(docp->intervals("events")[0].end == 3.0);
    // App auto-sized the root to the surface; the new block is painted.
    CHECK(s.pixel_at(Point{320, 170}) == colors::blue);
  }

  // --- undo/redo command stacks (SPRINT-12) ---
  {
    auto docp = std::make_unique<Document>();
    *docp = make_doc();
    auto ed = std::make_unique<AnnotationEditor>(docp.get());
    ed->set_bounds(Rect{0, 0, kW, kH});

    CHECK(!ed->can_undo());
    CHECK(!ed->can_redo());

    // Drag-create cols 100..200 → [1.0, 2.01), active label = first of set.
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 150, 170)));
    ed->handle_message(mouse(MessageType::MouseMove, 250, 170));
    ed->handle_message(mouse(MessageType::MouseUp, 250, 170));
    CHECK(docp->intervals("events").size() == 1);
    const Interval created = docp->intervals("events")[0];
    CHECK(created.start == 1.0);
    CHECK(created.end == 2.01);
    CHECK(created.label == "speech");
    CHECK(ed->can_undo());
    CHECK(ed->undo_depth() == 1);

    // Ctrl+Z removes it; Ctrl+Y restores the exact interval.
    CHECK(ed->handle_message(key(keys::kCtrlZ)));
    CHECK(docp->intervals("events").empty());
    CHECK(ed->can_redo());
    CHECK(ed->handle_message(key(keys::kCtrlY)));
    CHECK(docp->intervals("events").size() == 1);
    CHECK(docp->intervals("events")[0].start == created.start);
    CHECK(docp->intervals("events")[0].end == created.end);
    CHECK(!ed->can_redo());  // redo stack consumed
    CHECK(ed->can_undo());

    // A new commit clears the redo tail.
    ed->handle_message(mouse(MessageType::MouseDown, 300, 170));
    ed->handle_message(mouse(MessageType::MouseMove, 349, 170));
    ed->handle_message(mouse(MessageType::MouseUp, 349, 170));
    CHECK(!ed->can_redo());
  }

  // --- undo/redo: move / resize / delete ---
  {
    auto docp = std::make_unique<Document>();
    *docp = make_doc();
    add_iv(*docp, "events", 1.0, 2.0, "speech");
    auto ed = std::make_unique<AnnotationEditor>(docp.get());
    ed->set_bounds(Rect{0, 0, kW, kH});

    // Move: body drag cols 130→180 = +0.5 s.
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 180, 170)));
    ed->handle_message(mouse(MessageType::MouseMove, 230, 170));
    ed->handle_message(mouse(MessageType::MouseUp, 230, 170));
    CHECK(docp->intervals("events")[0].start == 1.5);
    CHECK(docp->intervals("events")[0].end == 2.5);
    CHECK(ed->handle_message(key(keys::kCtrlZ)));
    CHECK(docp->intervals("events")[0].start == 1.0);
    CHECK(docp->intervals("events")[0].end == 2.0);
    CHECK(!ed->can_undo());

    // Resize: right edge (col 198 ∈ edge zone of c1=200) dragged to col 230.
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 248, 170)));
    ed->handle_message(mouse(MessageType::MouseMove, 280, 170));
    ed->handle_message(mouse(MessageType::MouseUp, 280, 170));
    CHECK(docp->intervals("events")[0].end == 2.3);
    CHECK(ed->handle_message(key(keys::kCtrlZ)));
    CHECK(docp->intervals("events")[0].end == 2.0);

    // Delete: click-select, then Del; undo re-adds the same interval.
    CHECK(ed->handle_message(mouse(MessageType::MouseDown, 180, 170)));
    ed->handle_message(mouse(MessageType::MouseUp, 180, 170));
    CHECK(ed->selected_index() == 0);
    CHECK(ed->handle_message(key(127)));
    CHECK(docp->intervals("events").empty());
    CHECK(ed->handle_message(key(keys::kCtrlZ)));
    CHECK(docp->intervals("events").size() == 1);
    CHECK(docp->intervals("events")[0].start == 1.0);
    CHECK(docp->intervals("events")[0].end == 2.0);
    CHECK(docp->intervals("events")[0].label == "speech");
  }

  // --- undo/redo: stack lifecycle ---
  {
    Document other;
    other.audio().duration_sec = 4.0;
    other.audio().sample_rate = 16000;
    Tier t;
    t.name = "events";
    t.kind = TierKind::Span;
    t.labels.labels = {"speech"};
    other.add_tier(std::move(t));

    auto docp = std::make_unique<Document>();
    *docp = make_doc();
    auto ed = std::make_unique<AnnotationEditor>(docp.get());
    ed->set_bounds(Rect{0, 0, kW, kH});
    add_iv(*docp, "events", 1.0, 2.0, "speech");
    ed->handle_message(mouse(MessageType::MouseDown, 180, 170));
    ed->handle_message(mouse(MessageType::MouseMove, 230, 170));
    ed->handle_message(mouse(MessageType::MouseUp, 230, 170));
    CHECK(ed->can_undo());

    // Attaching a new document clears both stacks.
    ed->set_document(&other);
    CHECK(!ed->can_undo());
    CHECK(!ed->can_redo());
    CHECK(!ed->undo());
    CHECK(!ed->redo());

    // Stale record: the interval it references is gone behind the editor's
    // back — undo consumes it without applying, redo stays unable to apply.
    ed->set_document(docp.get());
    add_iv(*docp, "events", 0.5, 1.0, "noise");
    // cols 150..200 — clear of the fixture's edge zones (46..54, 96..104)
    // so this is a pure create, not an edge resize.
    ed->handle_message(mouse(MessageType::MouseDown, 200, 170));
    ed->handle_message(mouse(MessageType::MouseMove, 250, 170));
    ed->handle_message(mouse(MessageType::MouseUp, 250, 170));
    CHECK(ed->can_undo());
    CHECK(docp->intervals("events").size() == 2);
    docp->remove_interval("events", 1);  // yank the created [1.5,2.01) out
    CHECK(!ed->handle_message(key(keys::kCtrlZ)));
    CHECK(!ed->can_undo());
  }

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_gui_annotation_editor OK\n";
  return 0;
}