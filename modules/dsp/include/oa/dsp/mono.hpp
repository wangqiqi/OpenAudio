#pragma once

#include <oa/core/core.hpp>

#include <vector>

namespace oa {
namespace dsp {

/// Writes the channel-mixed mono signal (num_frames samples) to `out`.
/// `out` must have room for input.num_frames() floats.
inline void mix_to_mono_into(const AudioBuffer& input, float* out) {
  const int ch = input.num_channels();
  const int n = input.num_frames();
  const float* in = input.data();
  for (int i = 0; i < n; ++i) {
    float s = 0.f;
    for (int c = 0; c < ch; ++c) {
      s += in[i * ch + c];
    }
    out[i] = s / static_cast<float>(ch);
  }
}

/// Average all channels of `input` into a mono signal (length = num_frames).
inline std::vector<float> mix_to_mono(const AudioBuffer& input) {
  std::vector<float> mono(static_cast<std::size_t>(input.num_frames()), 0.f);
  mix_to_mono_into(input, mono.data());
  return mono;
}

}  // namespace dsp
}  // namespace oa
