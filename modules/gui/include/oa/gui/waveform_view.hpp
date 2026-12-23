#pragma once

#include "types.hpp"
#include "widget.hpp"

#include <oa/core/types.hpp>

namespace oa {
namespace gui {

/// Renders an audio waveform as a per-column peak envelope: every pixel
/// column shows the largest absolute sample of its frame range as a
/// vertical bar centered on the widget's midline (silence = 1px dot).
/// An optional playback cursor draws as a full-height line at the
/// cursor's frame.
///
/// The buffer is borrowed (non-owning) and may be null — a null or empty
/// buffer paints nothing. Fully deterministic: integer column mapping,
/// peak scaling = round(peak * max_amp).
///
/// Waveform rendering contract, shared with oa::highgui's renderWaveform
/// (review-2026-12.md P2): the palette is aligned — the default wave color
/// (colors::blue = RGB(60,110,210)) matches highgui's envelope color. The
/// envelope algorithms stay deliberately different per rendering context:
/// WaveformView draws per-column peaks scaled to height/2−1 with no
/// reference lines; highgui mixes to mono, scales to ±0.45×height and adds
/// ±full-scale reference lines. One palette, two documented envelope
/// conventions — see modules/highgui/include/oa/highgui/highgui.hpp.
class WaveformView : public Widget {
 public:
  explicit WaveformView(const oa::AudioBuffer* waveform = nullptr);

  void set_waveform(const oa::AudioBuffer* w) { waveform_ = w; }
  const oa::AudioBuffer* waveform() const { return waveform_; }

  /// Playback cursor in frames; negative hides the cursor. Out-of-range
  /// values clamp to the visible span at draw time.
  void set_cursor_frame(int frame) { cursor_frame_ = frame; }
  int cursor_frame() const { return cursor_frame_; }

  /// Waveform/cursor tint overrides. No in-tree consumer yet — kept on the
  /// public API surface for hosts that theme their rendering (ROADMAP A-10).
  void set_waveform_color(Color c) { wave_color_ = c; }
  Color waveform_color() const { return wave_color_; }
  void set_cursor_color(Color c) { cursor_color_ = c; }
  Color cursor_color() const { return cursor_color_; }

  void paint(Surface& s) override;

 private:
  const oa::AudioBuffer* waveform_ = nullptr;
  int cursor_frame_ = -1;
  Color wave_color_ = colors::blue;
  Color cursor_color_ = colors::red;
};

}  // namespace gui
}  // namespace oa