#include "oa/gui/app.hpp"

namespace oa {
namespace gui {

App::App(std::unique_ptr<Widget> root) : root_(std::move(root)) {}

int App::step(Surface& surface) {
  if (!root_ || quit_) return 0;

  // The root widget occupies the whole surface (root = window). Keeping it
  // in sync here means apps never size it by hand — an unsized root would
  // clip its whole subtree away in paint_tree() and paint nothing.
  const Rect full{0, 0, surface.width(), surface.height()};
  if (root_->bounds() != full) root_->set_bounds(full);

  // Snapshot: only messages posted before this round are dispatched, so a
  // handler that posts its own messages can never make step() spin.
  const std::size_t n = queue_.size();
  int dispatched = 0;
  for (std::size_t i = 0; i < n; ++i) {
    Message msg{};
    if (!queue_.next(msg)) break;
    ++dispatched;
    if (msg.type == MessageType::Quit) {
      quit_ = true;
      break;  // drop anything queued behind the Quit
    }
    root_->handle_message(msg);
  }

  root_->paint_tree(surface);
  return dispatched;
}

bool App::run(Surface& surface) {
  while (!quit_) {
    if (step(surface) == 0) break;  // queue drained
  }
  return quit_;
}

}  // namespace gui
}  // namespace oa