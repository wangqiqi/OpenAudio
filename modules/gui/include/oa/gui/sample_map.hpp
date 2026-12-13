#pragma once

namespace oa {
namespace gui {

/// Deterministic frame ↔ horizontal-column mapping shared by
/// WaveformView and AnnotationLayer so annotation markers line up with
/// the waveform. Integer arithmetic only (no floats); out-of-range
/// inputs clamp. Column c covers frames [c*frames/width, (c+1)*frames/width).
inline int frame_to_column(int frame, int width, int num_frames) {
  if (width <= 0 || num_frames <= 0) return 0;
  if (frame <= 0) return 0;
  if (frame >= num_frames) return width - 1;
  return static_cast<int>(static_cast<long long>(frame) * width / num_frames);
}

inline int column_to_frame(int column, int width, int num_frames) {
  if (width <= 0 || num_frames <= 0) return 0;
  if (column <= 0) return 0;
  if (column >= width) return num_frames - 1;
  return static_cast<int>(static_cast<long long>(column) * num_frames / width);
}

}  // namespace gui
}  // namespace oa