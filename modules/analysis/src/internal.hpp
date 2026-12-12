#pragma once

// Internal helpers shared by the analysis module's translation units.

#include <oa/analysis/analysis.hpp>

#include <algorithm>
#include <vector>

namespace oa {
namespace analysis {
namespace internal {

/// Runs of `speech` at least min_speech_frames long become segments; each is
/// widened by pad_frames (clamped to the frame range).
inline std::vector<TimeSegment> segments_from_mask(const std::vector<bool>& speech,
                                                   int min_speech_frames, int pad_frames,
                                                   int hop_length, int frame_length,
                                                   int sample_rate) {
  std::vector<TimeSegment> segs;
  if (speech.empty() || hop_length <= 0 || sample_rate <= 0) {
    return segs;
  }
  const double hop_sec = static_cast<double>(hop_length) / static_cast<double>(sample_rate);
  const double frame_sec = static_cast<double>(frame_length) / static_cast<double>(sample_rate);
  const int n = static_cast<int>(speech.size());

  int i = 0;
  while (i < n) {
    while (i < n && !speech[static_cast<std::size_t>(i)]) {
      ++i;
    }
    if (i >= n) {
      break;
    }
    int start = i;
    while (i < n && speech[static_cast<std::size_t>(i)]) {
      ++i;
    }
    int end = i;  // exclusive
    if (end - start < min_speech_frames) {
      continue;
    }
    start = std::max(0, start - pad_frames);
    end = std::min(n, end + pad_frames);
    TimeSegment seg;
    seg.start_sec = start * hop_sec;
    seg.end_sec = end * hop_sec + frame_sec;
    segs.push_back(seg);
  }
  return segs;
}

/// Linearly interpolated quantile of frame levels (the numpy default);
/// sorts a copy.
inline double quantile(std::vector<float> values, float q) {
  std::sort(values.begin(), values.end());
  const double pos = static_cast<double>(q) * static_cast<double>(values.size() - 1);
  const std::size_t lo = static_cast<std::size_t>(pos);
  const std::size_t hi = std::min(lo + 1, values.size() - 1);
  const double frac = pos - static_cast<double>(lo);
  return values[lo] + frac * (values[hi] - values[lo]);
}

}  // namespace internal
}  // namespace analysis
}  // namespace oa
