// Unit tests for oa::gui — geometry, headless surface + clipping, message
// queue, widget tree hit-testing, message dispatch, clipped painting, the
// TASK-002 widgets (built-in font, Label, Button, Slider, StackContainer),
// TASK-003: WaveformView peak-envelope rendering + cursor,
// AnnotationLayer markers and click-to-add/near-remove, TASK-004:
// the App runtime (message pump, deterministic repaint, quit semantics),
// and TASK-005: annotation persistence (oa-gui-annotations v1).
// Style mirrors the other tests: hand-rolled CHECK, no framework.
//
// Section index (main() only calls these, in this order):
//   test_geometry             Rect contains/intersect/intersection + Point arithmetic.
//   test_raster_surface       fill / fill_rect / set_pixel readback + clip stack.
//   test_message_queue        FIFO order, clear.
//   test_widget_tree          Ownership, parents, hit-test visibility/enabled rules.
//   test_message_dispatch     Positional routing, topmost-first, fall-through.
//   test_paint_tree           Children paint clipped to parent; order; hidden subtrees.
//   test_task002_widgets      Built-in font, Label, Button, TASK-288 hover states,
//                             Slider, StackContainer.
//   test_help_overlay         Bottom key-help strip (SPRINT-19 TASK-244).
//   test_task003_waveform     WaveformView peak envelopes + cursor (shares buf).
//   test_task003_annotations  AnnotationLayer markers/clicks over the same buf.
//   test_task004_app          App runtime: pump, deterministic repaint, quit.
//   test_task005_persistence  save/load oa-gui-annotations v1 round-trip + errors.

#include <oa/gui/gui.hpp>

#include <cstdio>
#include <fstream>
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
namespace font = oa::gui::font;

namespace {

using oa::AudioBuffer;
using oa::AudioFormat;
using oa::gui::Annotation;
using oa::gui::AnnotationLayer;
using oa::gui::App;
using oa::gui::Button;
using oa::gui::Color;
using oa::gui::Container;
using oa::gui::HelpEntry;
using oa::gui::kHelpOverlayHeight;
using oa::gui::draw_help_overlay;
using oa::gui::Label;
using oa::gui::Message;
using oa::gui::MessageType;
using oa::gui::MessageQueue;
using oa::gui::Orientation;
using oa::gui::Point;
using oa::gui::RasterSurface;
using oa::gui::Rect;
using oa::gui::Slider;
using oa::gui::StackContainer;
using oa::gui::WaveformView;
using oa::gui::Widget;

/// Fills its whole bounds with one flat color (paint test target).
class FillWidget : public Widget {
 public:
  explicit FillWidget(Color c) : color_(c) {}
  void paint(oa::gui::Surface& s) override { s.fill_rect(bounds_, color_); }

 private:
  Color color_;
};

/// Records every message it receives; optionally consumes them.
class RecordingWidget : public Widget {
 public:
  bool consume = true;
  std::vector<Message> received;

  bool handle_message(const Message& msg) override {
    received.push_back(msg);
    return consume;
  }
  void paint(oa::gui::Surface& s) override { (void)s; }
};

}  // namespace

static void test_geometry() {
  const Rect r{10, 20, 30, 40};  // [10,40) x [20,60)
  CHECK(r.contains(Point{10, 20}));
  CHECK(r.contains(Point{39, 59}));
  CHECK(!r.contains(Point{40, 20}));  // half-open
  CHECK(!r.contains(Point{9, 20}));
  CHECK(r.right() == 40 && r.bottom() == 60);

  const Rect o{30, 50, 100, 100};
  CHECK(r.intersects(o));
  CHECK(r.intersection(o) == Rect(30, 50, 10, 10));
  CHECK(!Rect{0, 0, 10, 10}.intersects(Rect{20, 20, 5, 5}));
  CHECK(Rect{0, 0, 10, 10}.intersection(Rect{20, 20, 5, 5}) == Rect{});

  CHECK(Point{1, 2} + Point{3, 4} == Point(4, 6));
  CHECK(Point{5, 5} - Point{1, 2} == Point(4, 3));
}

static void test_raster_surface() {
  // --- RasterSurface: fill / rects / pixel readback ---
  {
    RasterSurface s(64, 48);
    CHECK(s.width() == 64 && s.height() == 48);
    CHECK(s.pixel_at(Point{0, 0}) == colors::transparent);

    s.fill(colors::dark_gray);
    CHECK(s.pixel_at(Point{0, 0}) == colors::dark_gray);
    CHECK(s.pixel_at(Point{63, 47}) == colors::dark_gray);

    s.fill_rect(Rect{4, 6, 10, 8}, colors::red);
    CHECK(s.pixel_at(Point{4, 6}) == colors::red);
    CHECK(s.pixel_at(Point{13, 13}) == colors::red);
    CHECK(s.pixel_at(Point{14, 6}) == colors::dark_gray);  // one past the rect

    s.set_pixel(Point{20, 20}, colors::blue);
    CHECK(s.pixel_at(Point{20, 20}) == colors::blue);

    // Out-of-bounds reads are transparent black, not UB.
    CHECK(s.pixel_at(Point{-1, 0}) == colors::transparent);
    CHECK(s.pixel_at(Point{0, 48}) == colors::transparent);
  }

  // --- clipping ---
  {
    RasterSurface s(32, 32);
    s.fill(colors::white);

    // A fill outside the clip must not touch pixels.
    s.push_clip(Rect{8, 8, 8, 8});
    CHECK(s.clip() == Rect(8, 8, 8, 8));
    s.fill_rect(Rect{0, 0, 32, 32}, colors::black);  // clipped to 8,8..16,16
    CHECK(s.pixel_at(Point{8, 8}) == colors::black);
    CHECK(s.pixel_at(Point{15, 15}) == colors::black);
    CHECK(s.pixel_at(Point{16, 8}) == colors::white);
    CHECK(s.pixel_at(Point{0, 0}) == colors::white);

    // Nested clips intersect with the outer one.
    s.push_clip(Rect{12, 12, 20, 20});
    CHECK(s.clip() == Rect(12, 12, 4, 4));
    s.fill(colors::red);
    CHECK(s.pixel_at(Point{12, 12}) == colors::red);
    CHECK(s.pixel_at(Point{8, 8}) == colors::black);  // outer clip still holds
    s.pop_clip();
    CHECK(s.clip() == Rect(8, 8, 8, 8));
    s.pop_clip();
    CHECK(s.clip() == Rect(0, 0, 32, 32));  // back to full surface

    // set_pixel respects the clip too: inside paints, outside is skipped.
    s.push_clip(Rect{0, 0, 4, 4});
    s.set_pixel(Point{2, 2}, colors::green);   // inside the clip
    s.set_pixel(Point{20, 20}, colors::green); // outside — must be skipped
    s.pop_clip();
    CHECK(s.pixel_at(Point{2, 2}) == colors::green);
    CHECK(s.pixel_at(Point{20, 20}) == colors::white);  // never touched
  }
}

static void test_message_queue() {
  // --- MessageQueue: FIFO order ---
  {
    MessageQueue q;
    CHECK(q.empty());
    Message m;
    CHECK(!q.next(m));

    m = Message{};
    m.type = MessageType::MouseDown;
    m.pos = Point{1, 2};
    q.post(m);
    m = Message{};
    m.type = MessageType::Timer;
    m.user_int = 7;
    q.post(m);

    Message out;
    CHECK(q.next(out));
    CHECK(out.type == MessageType::MouseDown);
    CHECK(out.pos == Point(1, 2));
    CHECK(q.next(out));
    CHECK(out.type == MessageType::Timer && out.user_int == 7);
    CHECK(q.size() == 0);
    q.clear();
    CHECK(q.empty());
  }
}

static void test_widget_tree() {
  // --- widget tree: ownership, parents, hit-test rules ---
  {
    Container root;
    root.set_bounds(Rect{0, 0, 100, 100});
    auto* a = root.add(std::make_unique<FillWidget>(colors::red));
    auto* b = root.add(std::make_unique<FillWidget>(colors::blue));
    CHECK(root.child_count() == 2);
    CHECK(root.child(0) == a && root.child(1) == b);
    CHECK(root.child(2) == nullptr);
    CHECK(a->parent() == &root && b->parent() == &root);
    CHECK(root.add(nullptr) == nullptr);

    // hit_test: in bounds + visible + enabled.
    a->set_bounds(Rect{0, 0, 50, 50});
    b->set_bounds(Rect{40, 40, 50, 50});
    CHECK(a->hit_test(Point{10, 10}));
    CHECK(!a->hit_test(Point{60, 60}));
    a->set_visible(false);
    CHECK(!a->hit_test(Point{10, 10}));  // invisible passes through
    a->set_visible(true);
    a->set_enabled(false);
    CHECK(!a->hit_test(Point{10, 10}));  // disabled passes through
    a->set_enabled(true);
  }
}

static void test_message_dispatch() {
  // --- dispatch: positional routing, topmost first, fall-through ---
  {
    Container root;
    root.set_bounds(Rect{0, 0, 100, 100});
    auto* lower = static_cast<RecordingWidget*>(
        root.add(std::make_unique<RecordingWidget>()));
    auto* upper = static_cast<RecordingWidget*>(
        root.add(std::make_unique<RecordingWidget>()));
    lower->set_bounds(Rect{0, 0, 50, 50});
    upper->set_bounds(Rect{10, 10, 20, 20});

    Message md;
    md.type = MessageType::MouseDown;
    md.pos = Point{15, 15};  // hits upper (topmost) and lower
    CHECK(root.handle_message(md));
    CHECK(upper->received.size() == 1);
    CHECK(lower->received.empty());  // topmost consumed it

    // Topmost does not consume → next hit candidate gets it.
    upper->consume = false;
    CHECK(root.handle_message(md));
    CHECK(lower->received.size() == 1);

    // Outside every child → nobody consumes.
    md.pos = Point{90, 90};
    CHECK(!root.handle_message(md));

    // Non-positional messages are not routed by position.
    Message user;
    user.type = MessageType::User;
    user.user_int = 42;
    user.pos = Point{15, 15};  // would hit upper if routed
    CHECK(!root.handle_message(user));
    // Still 2: the fall-through MouseDown above was delivered to upper
    // (recorded, not consumed); the User message was NOT delivered.
    CHECK(upper->received.size() == 2);

    // KeyDown is positional.
    Message kd;
    kd.type = MessageType::KeyDown;
    kd.key = 65;
    kd.pos = Point{15, 15};
    CHECK(root.handle_message(kd));
    // KeyDown was delivered to upper first (recorded → 3) but not consumed,
    // so lower got it and consumed (→ 2).
    CHECK(upper->received.size() == 3);
    CHECK(lower->received.size() == 2);
  }
}

static void test_paint_tree() {
  // --- paint_tree: children paint, clipped to parent bounds ---
  {
    RasterSurface s(100, 100);

    Container root;
    root.set_bounds(Rect{0, 0, 50, 50});  // smaller than the surface
    // Child extends past the root's bounds — must be clipped at 50.
    root.add(std::make_unique<FillWidget>(colors::red))->set_bounds(Rect{30, 30, 40, 40});
    root.paint_tree(s);

    CHECK(s.pixel_at(Point{35, 35}) == colors::red);
    CHECK(s.pixel_at(Point{49, 49}) == colors::red);   // inside, painted
    CHECK(s.pixel_at(Point{50, 35}) == colors::transparent);  // clipped at root edge
    CHECK(s.pixel_at(Point{35, 50}) == colors::transparent);

    // Paint order: later siblings cover earlier ones.
    RasterSurface s2(10, 10);
    Container r2;
    r2.set_bounds(Rect{0, 0, 10, 10});
    r2.add(std::make_unique<FillWidget>(colors::blue))->set_bounds(Rect{0, 0, 10, 10});
    r2.add(std::make_unique<FillWidget>(colors::yellow))->set_bounds(Rect{2, 2, 4, 4});
    r2.paint_tree(s2);
    CHECK(s2.pixel_at(Point{0, 0}) == colors::blue);
    CHECK(s2.pixel_at(Point{3, 3}) == colors::yellow);  // yellow on top
    CHECK(s2.pixel_at(Point{8, 8}) == colors::blue);

    // Invisible widgets and their subtrees are skipped.
    RasterSurface s3(10, 10);
    Container r3;
    r3.set_bounds(Rect{0, 0, 10, 10});
    auto* hidden = r3.add(std::make_unique<FillWidget>(colors::green));
    hidden->set_bounds(Rect{0, 0, 10, 10});
    hidden->set_visible(false);
    r3.paint_tree(s3);
    CHECK(s3.pixel_at(Point{5, 5}) == colors::transparent);

    // Nested containers clip through every level.
    RasterSurface s4(40, 40);
    Container outer;
    outer.set_bounds(Rect{0, 0, 20, 20});
    auto* inner = static_cast<Container*>(outer.add(std::make_unique<Container>()));
    inner->set_bounds(Rect{10, 10, 40, 40});  // past outer's edge
    inner->add(std::make_unique<FillWidget>(colors::red))->set_bounds(Rect{0, 0, 40, 40});
    outer.paint_tree(s4);
    CHECK(s4.pixel_at(Point{15, 15}) == colors::red);
    CHECK(s4.pixel_at(Point{19, 19}) == colors::red);
    CHECK(s4.pixel_at(Point{20, 15}) == colors::transparent);  // clipped by outer
  }
}

static void test_task002_widgets() {
  // --- TASK-002: font, Label, Button, Slider, StackContainer ---
  {
    // Font metrics.
    CHECK(font::text_width("") == 0);
    CHECK(font::text_width("A") == 5);
    CHECK(font::text_width("AB") == 11);  // 2*6 - 1 trailing gap
    CHECK(font::text_width("00:12/01:30") == 65);
    CHECK(font::has_char(' ') && font::has_char('A') && font::has_char('~'));
    CHECK(!font::has_char('\n') && !font::has_char('\x7F'));

    // Glyph rendering: 'A' = "..#.. / .#.#. / #...# / #...# / ##### / #...# / #...#"
    RasterSurface s(20, 20);
    font::draw(s, "A", Point{0, 0}, colors::black);
    CHECK(s.pixel_at(Point{2, 0}) == colors::black);   // top middle
    CHECK(s.pixel_at(Point{0, 0}) == colors::transparent);
    CHECK(s.pixel_at(Point{4, 0}) == colors::transparent);
    CHECK(s.pixel_at(Point{0, 4}) == colors::black);   // crossbar
    CHECK(s.pixel_at(Point{4, 4}) == colors::black);
    CHECK(s.pixel_at(Point{0, 6}) == colors::black);   // feet
    // Space paints nothing; unknown chars advance without painting.
    RasterSurface s2(20, 10);
    font::draw(s2, "   ", Point{0, 0}, colors::black);
    CHECK(s2.pixel_at(Point{5, 3}) == colors::transparent);
    RasterSurface s3(20, 10);
    // NB: "\x01" "A" — adjacent literals. "\x01A" would be ONE char:
    // hex escapes greedily eat following hex digits.
    font::draw(s3, std::string("\x01" "A", 2), Point{0, 0}, colors::black);
    CHECK(s3.pixel_at(Point{6, 0}) == colors::transparent);  // skipped slot
    CHECK(s3.pixel_at(Point{8, 0}) == colors::black);        // 'A' at x=6
    // Drawing past the surface edge is clipped, not a crash.
    RasterSurface s4(10, 10);
    font::draw(s4, "AB", Point{8, 8}, colors::black);
    CHECK(s4.pixel_at(Point{9, 9}) == colors::black);  // 'A' r1 col1 → (9,9)
    CHECK(s4.pixel_at(Point{9, 8}) == colors::transparent);  // 'A' r0 col2 → (10,8) OOB

    // Label paints its text at the widget origin.
    Label label("Hi");
    label.set_bounds(Rect{0, 0, 40, 10});
    RasterSurface s5(40, 10);
    label.paint_tree(s5);
    CHECK(s5.pixel_at(Point{0, 0}) == colors::black);  // 'H' r0 = #...#
    CHECK(s5.pixel_at(Point{4, 0}) == colors::black);
    label.set_text("A");
    RasterSurface s6(40, 10);
    label.paint_tree(s6);
    CHECK(s6.pixel_at(Point{2, 0}) == colors::black);
    label.set_text_color(colors::red);
    RasterSurface s7(40, 10);
    label.paint_tree(s7);
    CHECK(s7.pixel_at(Point{2, 0}) == colors::red);

    // Button: press + release inside fires exactly one click.
    int clicks = 0;
    Button btn("OK");
    btn.set_bounds(Rect{0, 0, 20, 10});
    btn.set_on_click([&]() { ++clicks; });
    CHECK(btn.handle_message(Message{MessageType::MouseDown, Point{10, 5}}));
    CHECK(btn.pressed());
    CHECK(btn.handle_message(Message{MessageType::MouseUp, Point{10, 5}}));
    CHECK(!btn.pressed());
    CHECK(clicks == 1);
    // Press, drag outside, release → reset without firing.
    CHECK(btn.handle_message(Message{MessageType::MouseDown, Point{5, 5}}));
    CHECK(btn.pressed());
    CHECK(btn.handle_message(Message{MessageType::MouseUp, Point{50, 50}}));
    CHECK(!btn.pressed());
    CHECK(clicks == 1);
    // Disabled button ignores clicks and lets events pass.
    Button off("X");
    off.set_bounds(Rect{0, 0, 20, 10});
    int off_clicks = 0;
    off.set_on_click([&]() { ++off_clicks; });
    off.set_enabled(false);
    CHECK(!off.handle_message(Message{MessageType::MouseDown, Point{5, 5}}));
    CHECK(off_clicks == 0);

    // Mouse capture through a container: press inside, move/release far
    // outside — the button still sees the messages and stays consistent.
    int cap_clicks = 0;
    Container root;
    root.set_bounds(Rect{0, 0, 100, 40});
    auto* b2 = static_cast<Button*>(root.add(std::make_unique<Button>("Go")));
    b2->set_bounds(Rect{10, 10, 20, 10});
    b2->set_on_click([&]() { ++cap_clicks; });
    CHECK(root.handle_message(Message{MessageType::MouseDown, Point{15, 15}}));
    CHECK(b2->pressed());
    CHECK(root.handle_message(Message{MessageType::MouseMove, Point{90, 30}}));
    CHECK(b2->pressed());
    CHECK(root.handle_message(Message{MessageType::MouseUp, Point{90, 30}}));
    CHECK(!b2->pressed());
    CHECK(cap_clicks == 0);  // released outside → not a click

    // Capture found through nested containers too.
    int nest_clicks = 0;
    Container outer2;
    outer2.set_bounds(Rect{0, 0, 100, 40});
    auto* inner2 = static_cast<Container*>(outer2.add(std::make_unique<Container>()));
    inner2->set_bounds(Rect{0, 0, 100, 40});
    auto* b3 = static_cast<Button*>(inner2->add(std::make_unique<Button>("Deep")));
    b3->set_bounds(Rect{0, 0, 10, 10});
    b3->set_on_click([&]() { ++nest_clicks; });
    CHECK(outer2.handle_message(Message{MessageType::MouseDown, Point{5, 5}}));
    CHECK(b3->pressed());
    CHECK(outer2.handle_message(Message{MessageType::MouseMove, Point{50, 50}}));
    CHECK(b3->pressed());  // capture crosses the nesting boundary
    CHECK(outer2.handle_message(Message{MessageType::MouseUp, Point{5, 5}}));
    CHECK(nest_clicks == 1);

    // Button paint: light-gray backdrop, centered text; gray when pressed.
    RasterSurface sb(20, 10);
    Button pb("A");  // text width 5 → centered at x=7, y=1
    pb.set_bounds(Rect{0, 0, 20, 10});
    pb.paint_tree(sb);
    CHECK(sb.pixel_at(Point{0, 0}) == colors::light_gray);
    CHECK(sb.pixel_at(Point{9, 1}) == colors::black);  // 'A' top middle
    Button pb2("A");
    pb2.set_bounds(Rect{0, 0, 20, 10});
    pb2.handle_message(Message{MessageType::MouseDown, Point{10, 5}});
    RasterSurface sb2(20, 10);
    pb2.paint_tree(sb2);
    CHECK(sb2.pixel_at(Point{0, 0}) == colors::gray);  // pressed backdrop

    // --- TASK-288: Button hover/disabled visual states ---
    // A move over the idle button lights it up white.
    Button hb("A");
    hb.set_bounds(Rect{0, 0, 20, 10});
    CHECK(!hb.hovered());
    hb.handle_message(Message{MessageType::MouseMove, Point{10, 5}});  // hover never consumes (return false) — it must not swallow events
    CHECK(hb.hovered());
    RasterSurface sh(20, 10);
    hb.paint_tree(sh);
    CHECK(sh.pixel_at(Point{0, 0}) == colors::white);  // hover backdrop
    // Press wins over hover; a captured drag out un-hovers (gray body).
    CHECK(hb.handle_message(Message{MessageType::MouseDown, Point{10, 5}}));
    CHECK(hb.handle_message(Message{MessageType::MouseMove, Point{50, 50}}));
    CHECK(!hb.hovered());
    RasterSurface sh2(20, 10);
    hb.paint_tree(sh2);
    CHECK(sh2.pixel_at(Point{0, 0}) == colors::gray);  // pressed backdrop
    // Release outside: the capture release point is authoritative — idle.
    CHECK(hb.handle_message(Message{MessageType::MouseUp, Point{50, 50}}));
    CHECK(!hb.hovered());
    RasterSurface sh3(20, 10);
    hb.paint_tree(sh3);
    CHECK(sh3.pixel_at(Point{0, 0}) == colors::light_gray);  // idle again
    // Disabled: dark body + muted text, and moves cannot light it up
    // (Widget::hit_test gates positional messages on enabled).
    Button db("A");
    db.set_bounds(Rect{0, 0, 20, 10});
    db.set_enabled(false);
    CHECK(!db.handle_message(Message{MessageType::MouseMove, Point{10, 5}}));
    CHECK(!db.hovered());
    RasterSurface sd(20, 10);
    db.paint_tree(sd);
    CHECK(sd.pixel_at(Point{0, 0}) == colors::dark_gray);  // disabled body
    CHECK(sd.pixel_at(Point{9, 1}) == colors::gray);       // muted text

    // Slider: integer value mapping, change callbacks, capture.
    Slider sl(0, 100);
    sl.set_bounds(Rect{0, 0, 42, 10});  // travel span x ∈ [2, 34]
    std::vector<int> changes;
    sl.set_on_change([&](int v) { changes.push_back(v); });
    CHECK(sl.value() == 0);
    sl.set_value(50);
    CHECK(sl.value() == 50);
    CHECK(changes.empty());  // programmatic set stays silent
    CHECK(sl.handle_message(Message{MessageType::MouseDown, Point{34, 5}}));
    CHECK(sl.value() == 100);
    CHECK(changes.size() == 1 && changes[0] == 100);
    CHECK(sl.handle_message(Message{MessageType::MouseMove, Point{18, 5}}));
    CHECK(sl.value() == 50);  // t=16 of span 32 → 50
    CHECK(changes.size() == 2 && changes[0] == 100 && changes[1] == 50);
    CHECK(sl.handle_message(Message{MessageType::MouseUp, Point{18, 5}}));
    CHECK(!sl.captures_mouse());
    sl.set_value(500);
    CHECK(sl.value() == 100);  // clamped
    sl.set_value(-5);
    CHECK(sl.value() == 0);

    // Drag beyond the slider bounds still tracks (mouse capture).
    Container root3;
    root3.set_bounds(Rect{0, 0, 100, 40});
    auto* sl2 = static_cast<Slider*>(root3.add(std::make_unique<Slider>(0, 100)));
    sl2->set_bounds(Rect{0, 0, 42, 10});
    CHECK(root3.handle_message(Message{MessageType::MouseDown, Point{10, 5}}));
    CHECK(sl2->captures_mouse());
    CHECK(root3.handle_message(Message{MessageType::MouseMove, Point{99, 5}}));
    CHECK(sl2->value() == 100);  // x clamped to the travel span
    CHECK(root3.handle_message(Message{MessageType::MouseUp, Point{99, 5}}));
    CHECK(!sl2->captures_mouse());

    // Slider paint: track + blue fill + dark knob.
    RasterSurface ss(42, 10);
    Slider ps(0, 100);
    ps.set_bounds(Rect{0, 0, 42, 10});
    ps.set_value(50);  // knob at x=18, fill up to x=21
    ps.paint_tree(ss);
    CHECK(ss.pixel_at(Point{30, 4}) == colors::light_gray);  // track right of fill
    CHECK(ss.pixel_at(Point{10, 4}) == colors::blue);        // filled portion
    CHECK(ss.pixel_at(Point{20, 5}) == colors::dark_gray);   // knob covers track
    CHECK(ss.pixel_at(Point{0, 5}) == colors::transparent);  // left margin
    // At minimum value there is no fill.
    RasterSurface ss2(42, 10);
    Slider ps2(0, 100);
    ps2.set_bounds(Rect{0, 0, 42, 10});
    ps2.paint_tree(ss2);
    CHECK(ss2.pixel_at(Point{10, 4}) == colors::light_gray);
    CHECK(ss2.pixel_at(Point{4, 4}) == colors::dark_gray);  // knob at x=2

    // StackContainer: equal division with spacing, relayout on bounds/add.
    StackContainer stack(Orientation::Horizontal, 2);
    stack.set_bounds(Rect{0, 0, 100, 20});
    auto* c0 = stack.add(std::make_unique<Label>("a"));
    auto* c1 = stack.add(std::make_unique<Label>("b"));
    auto* c2 = stack.add(std::make_unique<Label>("c"));
    CHECK(c0->bounds() == (Rect{0, 0, 32, 20}));  // (100 - 2*2) / 3
    CHECK(c1->bounds() == (Rect{34, 0, 32, 20}));
    CHECK(c2->bounds() == (Rect{68, 0, 32, 20}));
    stack.set_bounds(Rect{0, 0, 65, 20});  // re-divide: (65 - 4) / 3 = 20
    CHECK(c0->bounds() == (Rect{0, 0, 20, 20}));
    CHECK(c1->bounds() == (Rect{22, 0, 20, 20}));
    CHECK(c2->bounds() == (Rect{44, 0, 20, 20}));

    StackContainer vstack(Orientation::Vertical, 0);
    vstack.set_bounds(Rect{0, 0, 10, 30});
    auto* v0 = vstack.add(std::make_unique<Label>("x"));
    auto* v1 = vstack.add(std::make_unique<Label>("y"));
    CHECK(v0->bounds() == (Rect{0, 0, 10, 15}));
    CHECK(v1->bounds() == (Rect{0, 15, 10, 15}));
    vstack.move_by(Point{5, 5});  // relayout around the new origin
    CHECK(v0->bounds() == (Rect{5, 5, 10, 15}));
    CHECK(v1->bounds() == (Rect{5, 20, 10, 15}));
    vstack.set_orientation(Orientation::Horizontal);  // now 2 across width 10
    CHECK(v0->bounds() == (Rect{5, 5, 5, 30}));
    CHECK(v1->bounds() == (Rect{10, 5, 5, 30}));
  }
}

static void test_help_overlay() {
  // --- help overlay: bottom key-help strip (SPRINT-19 TASK-244) ---
  {
    // Strip geometry: exactly kHelpOverlayHeight tall, dark backdrop, key
    // text white, action text light gray, nothing painted above the strip.
    RasterSurface s(120, 48);
    s.fill(colors::white);
    const HelpEntry entries[] = {{"Sp", "play"}, {"?", "help"}};
    draw_help_overlay(s, entries, 2);
    CHECK(s.pixel_at(Point{1, 47}) == colors::dark_gray);
    CHECK(s.pixel_at(Point{1, 48 - kHelpOverlayHeight - 1}) == colors::white);
    bool key_text = false, action_text = false;
    for (int y = 48 - kHelpOverlayHeight; y < 48; ++y) {
      for (int x = 0; x < 120; ++x) {
        const Color c = s.pixel_at(Point{x, y});
        key_text = key_text || c == colors::white;
        action_text = action_text || c == colors::light_gray;
      }
    }
    CHECK(key_text);
    CHECK(action_text);

    // Empty entry list: bare strip still paints.
    RasterSurface bare(40, 24);
    bare.fill(colors::white);
    draw_help_overlay(bare, entries, 0);
    CHECK(bare.pixel_at(Point{1, 23}) == colors::dark_gray);
    CHECK(bare.pixel_at(Point{4, 15}) == colors::dark_gray);  // no glyphs

    // Surface shorter than the strip: no-op, nothing painted.
    RasterSurface tiny(40, 10);
    tiny.fill(colors::white);
    draw_help_overlay(tiny, entries, 2);
    CHECK(tiny.pixel_at(Point{1, 9}) == colors::white);
  }
}

static void test_task003_waveform(AudioBuffer& buf) {
  // --- TASK-003: WaveformView ---
  {
    // Null / empty waveform paints nothing.
    WaveformView wv0;
    wv0.set_bounds(Rect{0, 0, 10, 10});
    RasterSurface s0(10, 10);
    wv0.paint_tree(s0);
    CHECK(s0.pixel_at(Point{5, 5}) == colors::transparent);
    AudioBuffer empty_buf;  // default: 0 frames
    WaveformView wv_e(&empty_buf);
    wv_e.set_bounds(Rect{0, 0, 10, 10});
    RasterSurface s0b(10, 10);
    wv_e.paint_tree(s0b);
    CHECK(s0b.pixel_at(Point{5, 5}) == colors::transparent);

    // Silence: every column shows a 1px dot on the midline (mid = 10).
    WaveformView wv(&buf);
    wv.set_bounds(Rect{0, 0, 100, 20});
    // Palette contract: the default wave color is pinned to RGB(60,110,210)
    // — the same value highgui's renderWaveform envelopes with
    // (review-2026-12.md P2).
    CHECK(wv.waveform_color() == Color{60, 110, 210});
    RasterSurface s1(100, 20);
    wv.paint_tree(s1);
    for (int x = 0; x < 100; x += 7) {
      CHECK(s1.pixel_at(Point{x, 10}) == colors::blue);
      CHECK(s1.pixel_at(Point{x, 9}) == colors::transparent);
      CHECK(s1.pixel_at(Point{x, 11}) == colors::transparent);
    }

    // Peak envelope: 100 columns / 100 frames → one frame per column.
    // A 0.8 sample at frame 5 → column 5: amp = round(0.8 * 9) = 7 →
    // rows 3..17 filled at x=5.
    buf.data()[5] = 0.8f;
    RasterSurface s2(100, 20);
    wv.paint_tree(s2);
    CHECK(s2.pixel_at(Point{5, 3}) == colors::blue);
    CHECK(s2.pixel_at(Point{5, 17}) == colors::blue);
    CHECK(s2.pixel_at(Point{5, 2}) == colors::transparent);
    CHECK(s2.pixel_at(Point{5, 18}) == colors::transparent);
    // Neighboring columns are silent.
    CHECK(s2.pixel_at(Point{1, 3}) == colors::transparent);
    CHECK(s2.pixel_at(Point{10, 3}) == colors::transparent);
    // Negative samples count too: -0.5 at frame 15 → column 15,
    // amp = round(0.5 * 9 + 0.5) = 5 → rows 5..15.
    buf.data()[15] = -0.5f;
    RasterSurface s3(100, 20);
    wv.paint_tree(s3);
    CHECK(s3.pixel_at(Point{15, 5}) == colors::blue);
    CHECK(s3.pixel_at(Point{15, 15}) == colors::blue);
    CHECK(s3.pixel_at(Point{15, 4}) == colors::transparent);

    // Stereo: peak is the max |sample| across channels (0.9 beats 0.1).
    const AudioFormat fmt2{16000, 2};
    AudioBuffer stereo(10, fmt2);
    stereo.data()[0] = 0.1f;   // frame 0, left
    stereo.data()[1] = -0.9f;  // frame 0, right
    WaveformView wv2(&stereo);
    wv2.set_bounds(Rect{0, 0, 10, 20});  // one frame per column
    RasterSurface s4(10, 20);
    wv2.paint_tree(s4);
    CHECK(s4.pixel_at(Point{0, 2}) == colors::blue);   // amp = round(8.1) = 8
    CHECK(s4.pixel_at(Point{0, 18}) == colors::blue);
    CHECK(s4.pixel_at(Point{0, 1}) == colors::transparent);

    // Cursor: full-height line at the cursor column; negative hides it.
    wv.set_cursor_frame(50);
    RasterSurface s5(100, 20);
    wv.paint_tree(s5);
    CHECK(s5.pixel_at(Point{50, 0}) == colors::red);
    CHECK(s5.pixel_at(Point{50, 19}) == colors::red);
    CHECK(s5.pixel_at(Point{49, 0}) == colors::transparent);
    wv.set_cursor_frame(-1);
    RasterSurface s6(100, 20);
    wv.paint_tree(s6);
    CHECK(s6.pixel_at(Point{50, 0}) == colors::transparent);  // cursor gone
    // Out-of-range cursor clamps to the last column.
    wv.set_cursor_frame(500);
    RasterSurface s6b(100, 20);
    wv.paint_tree(s6b);
    CHECK(s6b.pixel_at(Point{99, 0}) == colors::red);

    // Wider-than-surface view clips cleanly (no crash, no bleed).
    WaveformView wv3(&buf);
    wv3.set_bounds(Rect{0, 0, 200, 10});
    RasterSurface s7(50, 10);
    wv3.paint_tree(s7);
    CHECK(s7.pixel_at(Point{49, 5}) == colors::blue);  // mid = 5
  }
}

static void test_task003_annotations(AudioBuffer& buf) {
  // --- AnnotationLayer ---
  {
    const AudioFormat fmt{16000, 1};

    // Markers render as ticks from the top at the mapped column.
    AnnotationLayer al(&buf);
    al.set_bounds(Rect{0, 0, 100, 20});
    al.add(Annotation{50, "mark"});
    RasterSurface sa(100, 20);
    al.paint_tree(sa);
    CHECK(sa.pixel_at(Point{50, 0}) == colors::yellow);
    CHECK(sa.pixel_at(Point{50, 5}) == colors::yellow);  // kMarkerHeight = 6
    CHECK(sa.pixel_at(Point{50, 6}) == colors::transparent);
    CHECK(sa.pixel_at(Point{49, 0}) == colors::transparent);

    // add() keeps the list sorted by frame.
    al.add(Annotation{30, ""});
    CHECK(al.size() == 2);
    CHECK(al.at(0).frame == 30 && al.at(1).frame == 50);

    // Click far from markers adds at the clicked frame; on_changed fires.
    int changes = 0;
    al.set_on_changed([&]() { ++changes; });
    CHECK(al.handle_message(Message{MessageType::MouseDown, Point{80, 10}}));
    CHECK(al.size() == 3);
    CHECK(al.at(2).frame == 80);
    CHECK(changes == 1);

    // Click near a marker removes it (leftmost match); just outside the
    // radius adds instead.
    CHECK(al.handle_message(Message{MessageType::MouseDown, Point{51, 10}}));
    CHECK(al.size() == 2);
    CHECK(al.at(0).frame == 30 && al.at(1).frame == 80);
    CHECK(changes == 2);
    CHECK(al.handle_message(Message{MessageType::MouseDown, Point{55, 10}}));
    CHECK(al.size() == 3);  // frame 55 added back
    CHECK(changes == 3);

    // Clicks outside bounds / while disabled do nothing.
    CHECK(!al.handle_message(Message{MessageType::MouseDown, Point{200, 10}}));
    al.set_enabled(false);
    CHECK(!al.handle_message(Message{MessageType::MouseDown, Point{10, 10}}));
    al.set_enabled(true);

    // No timeline → no mapping: clicks ignored, nothing painted.
    AnnotationLayer al2;
    al2.set_bounds(Rect{0, 0, 100, 20});
    CHECK(!al2.handle_message(Message{MessageType::MouseDown, Point{10, 10}}));
    CHECK(al2.size() == 0);
    RasterSurface sb(100, 20);
    al2.paint_tree(sb);
    CHECK(sb.pixel_at(Point{10, 0}) == colors::transparent);

    // Model APIs: remove_at / clear.
    AudioBuffer buf2(200, fmt);
    AnnotationLayer al4(&buf2);
    al4.set_bounds(Rect{0, 0, 100, 20});
    al4.add(Annotation{150, ""});
    CHECK(al4.remove_at(0));
    CHECK(al4.size() == 0);
    CHECK(!al4.remove_at(5));
    al4.add(Annotation{150, ""});
    al4.clear();
    CHECK(al4.size() == 0);
    // Different frames/width mapping: frame 150 of 200 → column 75.
    al4.add(Annotation{150, ""});
    RasterSurface sd(100, 20);
    al4.paint_tree(sd);
    CHECK(sd.pixel_at(Point{75, 0}) == colors::yellow);
    CHECK(sd.pixel_at(Point{74, 0}) == colors::transparent);
    // Click at column 25 → frame 50, sorted before 150.
    CHECK(al4.handle_message(Message{MessageType::MouseDown, Point{25, 10}}));
    CHECK(al4.size() == 2);
    CHECK(al4.at(0).frame == 50 && al4.at(1).frame == 150);
    // Marker color is configurable.
    al4.set_marker_color(colors::green);
    al4.add(Annotation{100, ""});
    RasterSurface se(100, 20);
    al4.paint_tree(se);
    CHECK(se.pixel_at(Point{50, 0}) == colors::green);  // frame 100 → column 50

    // Overlay: layer on top of the waveform — clicks hit the layer,
    // paint shows both (marker over waveform pixels).
    Container root;
    root.set_bounds(Rect{0, 0, 100, 20});
    auto* wv4 = static_cast<WaveformView*>(root.add(std::make_unique<WaveformView>(&buf)));
    wv4->set_bounds(Rect{0, 0, 100, 20});
    auto* al3 = static_cast<AnnotationLayer*>(root.add(std::make_unique<AnnotationLayer>(&buf)));
    al3->set_bounds(Rect{0, 0, 100, 20});
    buf.data()[50] = 0.7f;  // peak in column 50 → amp = round(6.3) = 6
    CHECK(root.handle_message(Message{MessageType::MouseDown, Point{50, 15}}));
    CHECK(al3->size() == 1 && al3->at(0).frame == 50);
    RasterSurface sc(100, 20);
    root.paint_tree(sc);
    CHECK(sc.pixel_at(Point{50, 0}) == colors::yellow);  // marker on top
    CHECK(sc.pixel_at(Point{50, 10}) == colors::blue);   // waveform below marker zone
    CHECK(sc.pixel_at(Point{0, 10}) == colors::blue);    // other columns unaffected
  }
}

static void test_task004_app() {
  // --- TASK-004: App runtime (message pump, deterministic repaint, quit) ---
  {
    /// Records messages, counts paints, and posts one extra message back
    /// into the queue on its first hit (feed-forward test hook).
    class SpyWidget : public Widget {
     public:
      MessageQueue* post_back = nullptr;
      std::vector<Message> received;
      int paint_count = 0;

      bool handle_message(const Message& msg) override {
        received.push_back(msg);
        if (post_back && received.size() == 1) {
          // Positional, so it routes back down to this child on the next
          // round (non-positional messages only ever reach the root).
          post_back->post(Message{MessageType::MouseMove, Point{15, 15}});
        }
        return true;
      }
      void paint(oa::gui::Surface& s) override {
        ++paint_count;
        s.fill_rect(bounds_, colors::red);
      }
    };

    // 1) step(): FIFO dispatch through the tree + exactly one repaint.
    {
      auto root = std::make_unique<Container>();
      root->set_bounds(Rect{0, 0, 100, 50});
      auto* spy = new SpyWidget();
      root->add(std::unique_ptr<Widget>(spy));
      spy->set_bounds(Rect{10, 10, 20, 20});
      App app(std::move(root));
      RasterSurface s(100, 50);

      CHECK(app.queue().empty());
      CHECK(app.step(s) == 0);  // empty round still repaints once
      CHECK(spy->paint_count == 1);

      app.queue().post(Message{MessageType::MouseDown, Point{15, 15}});
      app.queue().post(Message{MessageType::MouseMove, Point{20, 20}});
      CHECK(app.step(s) == 2);
      CHECK(spy->received.size() == 2);
      CHECK(spy->received[0].type == MessageType::MouseDown);
      CHECK(spy->received[1].type == MessageType::MouseMove);
      CHECK(spy->paint_count == 2);  // one repaint per step, not per message
      CHECK(s.pixel_at(Point{15, 15}) == colors::red);
    }

    // 2) Messages posted by a handler during dispatch are picked up by the
    //    next round: step() is a snapshot, run() drains.
    {
      auto root = std::make_unique<Container>();
      root->set_bounds(Rect{0, 0, 100, 50});
      auto* spy = new SpyWidget();
      root->add(std::unique_ptr<Widget>(spy));
      spy->set_bounds(Rect{10, 10, 20, 20});
      App app(std::move(root));
      spy->post_back = &app.queue();
      RasterSurface s(100, 50);

      app.queue().post(Message{MessageType::MouseDown, Point{15, 15}});
      CHECK(app.step(s) == 1);           // only the snapshot message
      CHECK(app.queue().size() == 1);    // handler-posted User still pending
      CHECK(app.run(s) == false);        // drains it, no quit
      CHECK(spy->received.size() == 2);
      CHECK(spy->received[1].type == MessageType::MouseMove);
    }

    // 3) Quit: delivered, everything behind it dropped, later steps no-op.
    {
      auto root = std::make_unique<Container>();
      root->set_bounds(Rect{0, 0, 100, 50});
      auto* spy = new SpyWidget();
      root->add(std::unique_ptr<Widget>(spy));
      spy->set_bounds(Rect{10, 10, 20, 20});
      App app(std::move(root));
      RasterSurface s(100, 50);

      app.queue().post(Message{MessageType::MouseDown, Point{15, 15}});
      app.queue().post(Message{MessageType::Quit});
      app.queue().post(Message{MessageType::MouseMove, Point{20, 20}});
      CHECK(app.run(s) == true);
      CHECK(app.quit_requested());
      CHECK(spy->received.size() == 1);  // MouseMove behind Quit dropped
      CHECK(app.step(s) == 0);           // post-quit steps are no-ops
      CHECK(spy->paint_count == 1);      // ... including the repaint
    }

    // 4) request_quit() posts the Quit message.
    {
      auto root = std::make_unique<Container>();
      root->set_bounds(Rect{0, 0, 100, 50});
      auto* spy = new SpyWidget();
      root->add(std::unique_ptr<Widget>(spy));
      App app(std::move(root));
      RasterSurface s(100, 50);

      app.request_quit();
      CHECK(app.run(s) == true);
      CHECK(app.queue().empty());
    }

    // 5) Full path: App -> Container -> Button click via injected events.
    {
      auto root = std::make_unique<Container>();
      root->set_bounds(Rect{0, 0, 100, 50});
      auto* btn = static_cast<Button*>(root->add(std::make_unique<Button>("Go")));
      btn->set_bounds(Rect{10, 10, 40, 20});
      int clicks = 0;
      btn->set_on_click([&clicks] { ++clicks; });
      App app(std::move(root));
      RasterSurface s(100, 50);

      app.queue().post(Message{MessageType::MouseDown, Point{20, 18}});
      app.queue().post(Message{MessageType::MouseUp, Point{20, 18}});
      CHECK(app.run(s) == false);
      CHECK(clicks == 1);
    }

    // 6) step() sizes the root widget to the whole surface (root = window).
    //    A root left at zero bounds would clip its subtree away in
    //    paint_tree() and paint nothing — the auto-size removes that
    //    footgun (it silently blanked the player sample's first frame).
    {
      auto root = std::make_unique<Container>();
      auto* btn =
          static_cast<Button*>(root->add(std::make_unique<Button>("Go")));
      btn->set_bounds(Rect{4, 4, 40, 16});
      App app(std::move(root));
      RasterSurface s(64, 48);

      app.step(s);
      CHECK(app.root()->bounds() == Rect{0, 0, 64, 48});
      CHECK(s.pixel_at(Point{6, 6}) == colors::light_gray);    // button body
      CHECK(s.pixel_at(Point{60, 40}) == colors::transparent);  // untouched
    }
  }
}

static void test_task005_persistence() {
  // --- TASK-005: annotation persistence (oa-gui-annotations v1) ---
  {
    using oa::gui::load_annotations;
    using oa::gui::save_annotations;
    const std::string path = "test_gui_annotations.tmp";  // ctest cwd

    // Round-trip: empty text, plain text, non-ASCII (bytes pass through).
    AnnotationLayer l1(nullptr);
    l1.add(Annotation{0, ""});
    l1.add(Annotation{42459, "hello world"});
    l1.add(Annotation{99999, "标注 ✓"});
    CHECK(save_annotations(path, l1).ok());
    AnnotationLayer l2(nullptr);
    CHECK(l2.size() == 0);
    CHECK(load_annotations(path, l2).ok());
    CHECK(l2.size() == 3);
    CHECK(l2.at(0).frame == 0 && l2.at(0).text.empty());
    CHECK(l2.at(1).frame == 42459 && l2.at(1).text == "hello world");
    CHECK(l2.at(2).frame == 99999 && l2.at(2).text == "标注 ✓");

    // load() replaces the model and re-sorts (hand-edited files allowed).
    AnnotationLayer l3(nullptr);
    l3.add(Annotation{5, "old"});
    CHECK(load_annotations(path, l3).ok());
    CHECK(l3.size() == 3 && l3.at(0).frame == 0 && l3.at(2).frame == 99999);
    {
      std::ofstream f(path);
      f << "# oa-gui-annotations v1\n100 c\n10 a\n";
    }
    AnnotationLayer l4(nullptr);
    CHECK(load_annotations(path, l4).ok());
    CHECK(l4.size() == 2 && l4.at(0).frame == 10 && l4.at(1).frame == 100);

    // Comments + blank lines ignored; CRLF tolerated.
    {
      std::ofstream f(path, std::ios::binary);
      f << "# oa-gui-annotations v1\r\n# a comment\r\n\r\n7 x\r\n";
    }
    AnnotationLayer l5(nullptr);
    CHECK(load_annotations(path, l5).ok());
    CHECK(l5.size() == 1 && l5.at(0).frame == 7 && l5.at(0).text == "x");

    // A text starting with a space survives (exactly one separator eaten).
    {
      std::ofstream f(path);
      f << "# oa-gui-annotations v1\n3  indented\n";
    }
    AnnotationLayer l6(nullptr);
    CHECK(load_annotations(path, l6).ok());
    CHECK(l6.at(0).text == " indented");

    // CR/LF inside text are sanitized to spaces on save.
    AnnotationLayer l7(nullptr);
    l7.add(Annotation{1, "a\nb\r\nc"});
    CHECK(save_annotations(path, l7).ok());
    AnnotationLayer l8(nullptr);
    CHECK(load_annotations(path, l8).ok());
    CHECK(l8.size() == 1 && l8.at(0).text == "a b  c");  // \n, \r, \n → 3 spaces total

    // Error paths — all leave the model untouched, none throw.
    AnnotationLayer lx(nullptr);
    lx.add(Annotation{77, "keep me"});
    {
      std::ofstream f(path);
      f << "not an annotation file\n";
    }
    CHECK(!load_annotations(path, lx).ok());
    {
      std::ofstream f(path);
      f << "# oa-gui-annotations v2\n1 x\n";
    }
    CHECK(!load_annotations(path, lx).ok());
    {
      std::ofstream f(path);
      f << "# oa-gui-annotations v1\nabc x\n";
    }
    CHECK(!load_annotations(path, lx).ok());
    {
      std::ofstream f(path);  // frame out of int range
      f << "# oa-gui-annotations v1\n99999999999999 x\n";
    }
    CHECK(!load_annotations(path, lx).ok());
    CHECK(!load_annotations(path + ".missing", lx).ok());
    CHECK(!save_annotations("/nonexistent-dir/x.txt", l1).ok());
    CHECK(lx.size() == 1 && lx.at(0).frame == 77);  // model survived

    // Empty file and empty model.
    {
      std::ofstream f(path);
    }
    CHECK(!load_annotations(path, lx).ok());
    AnnotationLayer l9(nullptr);
    CHECK(save_annotations(path, l9).ok());
    AnnotationLayer l10(nullptr);
    CHECK(load_annotations(path, l10).ok());
    CHECK(l10.size() == 0);

    std::remove(path.c_str());
  }
}

int main() {
  test_geometry();
  test_raster_surface();
  test_message_queue();
  test_widget_tree();
  test_message_dispatch();
  test_paint_tree();
  test_task002_widgets();
  test_help_overlay();
  // TASK-003 shares one buffer between the waveform and annotation sections.
  const AudioFormat fmt{16000, 1};
  AudioBuffer buf(100, fmt);
  test_task003_waveform(buf);
  test_task003_annotations(buf);
  test_task004_app();
  test_task005_persistence();

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_gui OK\n";
  return 0;
}