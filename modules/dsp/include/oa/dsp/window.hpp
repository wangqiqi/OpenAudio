#pragma once

#include <cmath>
#include <string>
#include <vector>

namespace oa {
namespace dsp {

enum class WindowType { Hann, Hamming, Rectangular };

inline std::vector<float> make_window(int n_fft, WindowType type = WindowType::Hann) {
  std::vector<float> w(static_cast<std::size_t>(n_fft), 1.f);
  if (type == WindowType::Rectangular || n_fft <= 1) {
    return w;
  }
  for (int i = 0; i < n_fft; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(n_fft - 1);
    if (type == WindowType::Hann) {
      w[static_cast<std::size_t>(i)] = 0.5f - 0.5f * std::cos(2.f * 3.14159265358979323846f * t);
    } else if (type == WindowType::Hamming) {
      w[static_cast<std::size_t>(i)] = 0.54f - 0.46f * std::cos(2.f * 3.14159265358979323846f * t);
    }
  }
  return w;
}

}  // namespace dsp
}  // namespace oa
