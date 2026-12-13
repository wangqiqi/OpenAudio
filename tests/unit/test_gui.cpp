// Unit tests for oa::gui — geometry, headless surface + clipping, message
// queue, widget tree hit-testing, message dispatch, and clipped painting.
// Style mirrors the other tests: hand-rolled CHECK, no framework.

#include <oa/gui/gui.hpp>

#include <iostream>
#include <memory>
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

namespace {

using oa::gui::Color;
using oa::gui::Container;
using oa::gui::Message;
using oa::gui::MessageType;
using oa::gui::MessageQueue;
using oa::gui::Point;
using oa::gui::RasterSurface;
using oa::gui::Rect;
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

int main() {
  // --- geometry ---
  {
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

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_gui OK\n";
  return 0;
}