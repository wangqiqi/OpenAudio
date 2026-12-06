#include <oa/dsp/resample.hpp>

#include <algorithm>
#include <cmath>

namespace oa {
namespace dsp {

StatusOr<AudioBuffer> resample(const AudioBuffer& input, int target_sample_rate) {
  if (input.empty() || !input.format().valid()) {
    return Status::error(StatusCode::InvalidArg, "resample: empty input");
  }
  if (target_sample_rate <= 0) {
    return Status::error(StatusCode::InvalidArg, "resample: bad target rate");
  }
  if (target_sample_rate == input.sample_rate()) {
    return input.clone();
  }

  const int ch = input.num_channels();
  const double ratio =
      static_cast<double>(target_sample_rate) / static_cast<double>(input.sample_rate());
  const int out_frames =
      std::max(1, static_cast<int>(std::llround(static_cast<double>(input.num_frames()) * ratio)));

  AudioFormat fmt = input.format();
  fmt.sample_rate = target_sample_rate;
  AudioBuffer out(out_frames, fmt);

  const float* in = input.data();
  float* o = out.data();
  const int in_frames = input.num_frames();

  for (int i = 0; i < out_frames; ++i) {
    const double src = static_cast<double>(i) / ratio;
    int i0 = static_cast<int>(src);
    int i1 = i0 + 1;
    const float frac = static_cast<float>(src - static_cast<double>(i0));
    if (i0 >= in_frames) {
      i0 = in_frames - 1;
    }
    if (i1 >= in_frames) {
      i1 = in_frames - 1;
    }
    for (int c = 0; c < ch; ++c) {
      const float a = in[i0 * ch + c];
      const float b = in[i1 * ch + c];
      o[i * ch + c] = a + (b - a) * frac;
    }
  }
  return out;
}

}  // namespace dsp
}  // namespace oa
