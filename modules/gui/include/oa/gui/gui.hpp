#pragma once

// oa::gui — message-driven widget foundation (in-tree, zero third-party).
//
// Design absorbs GuiLite's core ideas — a posted-message event loop, a
// widget tree with virtual paint/hit-test, and a surface abstraction that
// decouples painting from window systems — implemented from scratch under
// this repo's conventions (Status/StatusOr, no exceptions, C++17).
// No GuiLite code is used; see docs/gui.md for the credit note.

#include <oa/gui/annotation_editor.hpp>
#include <oa/gui/annotation_layer.hpp>
#include <oa/gui/app.hpp>
#include <oa/gui/button.hpp>
#include <oa/gui/font.hpp>
#include <oa/gui/help_overlay.hpp>
#include <oa/gui/label.hpp>
#include <oa/gui/message.hpp>
#include <oa/gui/sample_map.hpp>
#include <oa/gui/slider.hpp>
#include <oa/gui/stack.hpp>
#include <oa/gui/surface.hpp>
#include <oa/gui/tier_lane.hpp>
#include <oa/gui/types.hpp>
#include <oa/gui/waveform_view.hpp>
#include <oa/gui/widget.hpp>
#include <oa/gui/x11.hpp>