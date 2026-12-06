#pragma once

#include <oa/core/core.hpp>

#include <cmath>
#include <string>

namespace oa {
namespace samples {

inline AudioBuffer make_tone(int sample_rate, double seconds, float freq_hz, float amp = 0.2f) {
  const int frames = static_cast<int>(sample_rate * seconds);
  AudioBuffer buf(frames, AudioFormat{sample_rate, 1});
  for (int i = 0; i < frames; ++i) {
    buf.data()[i] =
        amp * std::sin(2.f * 3.14159265f * freq_hz * static_cast<float>(i) / sample_rate);
  }
  return buf;
}

inline std::string default_testdata(const char* relative) {
#ifndef OA_TESTDATA_DIR
  return std::string(relative);
#else
  return std::string(OA_TESTDATA_DIR) + "/" + relative;
#endif
}

}  // namespace samples
}  // namespace oa
