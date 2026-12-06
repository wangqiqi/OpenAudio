#include <oa/analysis/analysis.hpp>

#include <cmath>

namespace oa {
namespace analysis {

StatusOr<VadResult> vadEnergy(const AudioBuffer& input, const VadOptions& opt) {
  if (input.empty() || opt.frame_length <= 0 || opt.hop_length <= 0) {
    return Status::error(StatusCode::InvalidArg, "vadEnergy: bad args");
  }
  const int ch = input.num_channels();
  const int n = input.num_frames();
  if (n < opt.frame_length) {
    return Status::error(StatusCode::InvalidArg, "vadEnergy: too short");
  }
  const int n_frames = 1 + (n - opt.frame_length) / opt.hop_length;
  VadResult out;
  out.hop_length = opt.hop_length;
  out.speech.assign(static_cast<std::size_t>(n_frames), false);

  for (int f = 0; f < n_frames; ++f) {
    const int start = f * opt.hop_length;
    double e = 0.0;
    for (int i = 0; i < opt.frame_length; ++i) {
      float s = 0.f;
      for (int c = 0; c < ch; ++c) {
        s += input.data()[(start + i) * ch + c];
      }
      s /= static_cast<float>(ch);
      e += static_cast<double>(s) * s;
    }
    e = std::sqrt(e / opt.frame_length);
    out.speech[static_cast<std::size_t>(f)] = (e >= opt.energy_threshold);
  }
  return out;
}

StatusOr<std::vector<float>> pitchF0(const AudioBuffer& /*input*/) {
  return Status::error(StatusCode::NotImplemented, "analysis::pitchF0 not implemented");
}

}  // namespace analysis
}  // namespace oa
