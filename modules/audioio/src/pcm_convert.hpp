#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace oa {
namespace audioio {

inline void float_to_s16(const float* src, std::int16_t* dst, std::size_t n) {
  for (std::size_t i = 0; i < n; ++i) {
    float v = std::max(-1.f, std::min(1.f, src[i]));
    dst[i] = static_cast<std::int16_t>(std::lrintf(v * 32767.f));
  }
}

inline void s16_to_float(const std::int16_t* src, float* dst, std::size_t n) {
  for (std::size_t i = 0; i < n; ++i) {
    dst[i] = static_cast<float>(src[i]) / 32768.f;
  }
}

}  // namespace audioio
}  // namespace oa
