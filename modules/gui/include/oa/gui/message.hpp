#pragma once

#include "types.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>

namespace oa {
namespace gui {

/// Event kinds flowing through the message queue (GuiLite's message-driven
/// core: nothing calls anything directly — the app loop dispatches these).
enum class MessageType {
  None,
  Paint,     ///< repaint request (the app redraws the surface)
  MouseMove, ///< pos = cursor position
  MouseDown, ///< pos = cursor position, button = mouse button (0 = left)
  MouseUp,   ///< pos = cursor position, button = mouse button (0 = left)
  KeyDown,   ///< key = platform-neutral key code (mapping lives in backends)
  Timer,     ///< user_int = timer id (player cursor ticks and friends)
  Quit,      ///< tear down the run loop
  User,      ///< user_int = payload (app → UI notifications, e.g. playback state)
};

/// One event. Plain data — no ownership, no behavior.
struct Message {
  MessageType type = MessageType::None;
  Point pos = {};  ///< cursor position (surface coordinates)
  int button = 0;  ///< mouse button (0 = left)
  int key = 0;     ///< key code for KeyDown
  int user_int = 0;         ///< payload for Timer / User
  std::int64_t user_data = 0; ///< wide payload for User (e.g. a frame offset)
};

/// FIFO message queue. The app owns one; input sources and timers post
/// into it, the app loop pops and dispatches.
class MessageQueue {
 public:
  void post(const Message& m) { q_.push_back(m); }

  /// Pop the oldest message; false when the queue is empty.
  bool next(Message& out) {
    if (q_.empty()) return false;
    out = q_.front();
    q_.pop_front();
    return true;
  }

  bool empty() const { return q_.empty(); }
  std::size_t size() const { return q_.size(); }
  void clear() { q_.clear(); }

 private:
  std::deque<Message> q_;
};

}  // namespace gui
}  // namespace oa