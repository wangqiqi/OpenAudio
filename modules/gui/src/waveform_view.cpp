#include "oa/gui/waveform_view.hpp"

#include "oa/gui/sample_map.hpp"

#include <cstddef>

namespace oa {
namespace gui {

WaveformView::WaveformView(const oa::AudioBuffer* waveform) : waveform_(waveform) {}

void WaveformView::paint(Surface& s) {
  const oa::AudioBuffer* w = waveform_;
  const Rect r = bounds_;
  if (!w || w->empty() || r.width <= 0 || r.height <= 0) return;

  const float* d = w->data();
  const int frames = w->num_frames();
  const int channels = w->num_channels();
  const int mid = r.y + r.height / 2;
  int max_amp = r.height / 2 - 1;
  if (max_amp < 0) max_amp = 0;

  // Frame boundary of a column edge (half-open ranges; col may be width,
  // giving the final boundary = frames).
  const auto frame_at = [&](int col) {
    return static_cast<int>(static_cast<long long>(col) * frames / r.width);
  };

  for (int col = 0; col < r.width; ++col) {
    int f0 = frame_at(col);
    int f1 = frame_at(col + 1);
    if (f1 <= f0) f1 = f0 + 1;  // up-sampled column: cover at least one frame
    float peak = 0.f;
    for (int f = f0; f < f1; ++f) {
      const float* row = d + static_cast<std::size_t>(f) * channels;
      for (int ch = 0; ch < channels; ++ch) {
        const float v = row[ch];
        const float a = v < 0.f ? -v : v;
        if (a > peak) peak = a;
      }
    }
    int amp = static_cast<int>(peak * max_amp + 0.5f);
    if (amp > max_amp) amp = max_amp;
    s.fill_rect(Rect{r.x + col, mid - amp, 1, 2 * amp + 1}, wave_color_);
  }

  if (cursor_frame_ >= 0) {
    const int cx = r.x + frame_to_column(cursor_frame_, r.width, frames);
    s.fill_rect(Rect{cx, r.y, 1, r.height}, cursor_color_);
  }
}

}  // namespace gui
}  // namespace oa