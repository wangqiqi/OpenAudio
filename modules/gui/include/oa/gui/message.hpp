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

/// Platform-neutral key codes for Message::key (ASCII-based; window
/// backends map native keys onto these — the mapping lives there, not
/// here). Widget-level concept: lives with the message contract, not
/// with any particular widget (TASK-339).
namespace keys {
inline constexpr int kBackspace = 8;
inline constexpr int kTab = 9;
inline constexpr int kEnter = 13;
inline constexpr int kEscape = 27;
inline constexpr int kSpace = 32;
inline constexpr int kQuestion = 0x3F;  // '?' — key-help overlay toggle (samples)
inline constexpr int kDelete = 127;  // ASCII DEL
// C0 control codes: Ctrl+letter maps to letter-'A'+1 (terminal
// convention). Window backends that see the Control mask emit these.
inline constexpr int kCtrlS = 19;  // Ctrl+S — save (via set_on_save)
inline constexpr int kCtrlY = 25;  // Ctrl+Y — redo
inline constexpr int kCtrlZ = 26;  // Ctrl+Z — undo
}  // namespace keys

}  // namespace gui
}  // namespace oa