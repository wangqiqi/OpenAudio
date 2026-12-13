#pragma once

#include "message.hpp"
#include "widget.hpp"

#include <functional>
#include <memory>

namespace oa {
namespace gui {

/// Message pump + repaint tick — the runtime half of the GuiLite idea:
/// widgets never call the app directly; they post messages, and the app
/// loop dispatches them.
///
/// The app owns the root widget and one MessageQueue. The caller owns the
/// Surface (a RasterSurface for headless runs and tests; a window backend
/// would own its own surface and pump step()/run() from its event loop).
///
/// Everything is deterministic and allocation-free per event: no timers of
/// its own, no threads — input sources and refresh clocks post into
/// queue(), and step() does exactly one dispatch round + one repaint.
class App {
 public:
  explicit App(std::unique_ptr<Widget> root);
  App(const App&) = delete;
  App& operator=(const App&) = delete;

  Widget* root() const { return root_.get(); }
  MessageQueue& queue() { return queue_; }

  /// Dispatch the messages posted so far (FIFO snapshot taken at entry),
  /// then repaint the root exactly once. A Quit message ends dispatch:
  /// messages behind it in the batch are dropped, and every later
  /// step()/run() is a no-op. Messages posted by handlers *during*
  /// dispatch are picked up by the next round — step() always terminates.
  /// Returns the number of messages dispatched.
  int step(Surface& surface);

  /// Keep stepping until the queue drains or a Quit arrives.
  /// Returns true when the app quit.
  bool run(Surface& surface);

  /// Post a Quit message; it takes effect on the next step()/run().
  void request_quit() { queue_.post(Message{MessageType::Quit}); }

  /// True once a Quit message has been dispatched.
  bool quit_requested() const { return quit_; }

  /// Window backends consult this before honoring a close request
  /// (WM_DELETE): a true return defers the quit so the UI can surface an
  /// unsaved-changes prompt — closing again after the guard has flagged
  /// goes through. Runs on the loop thread, same as message dispatch.
  void set_quit_guard(std::function<bool()> guard) { quit_guard_ = std::move(guard); }
  bool quit_blocked() const { return quit_guard_ && quit_guard_(); }

 private:
  std::unique_ptr<Widget> root_;
  MessageQueue queue_;
  bool quit_ = false;
  std::function<bool()> quit_guard_;
};

}  // namespace gui
}  // namespace oa