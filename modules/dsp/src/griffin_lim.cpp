#include <oa/dsp/stft.hpp>

#include <cmath>
#include <random>
#include <utility>

namespace oa {
namespace dsp {

StatusOr<AudioBuffer> griffin_lim(const Spectrogram& mag, const StftOptions& opt,
                                  const GriffinLimOptions& gl) {
  if (mag.n_frames <= 0 || mag.n_bins <= 0 || mag.data.empty()) {
    return Status::error(StatusCode::InvalidArg, "griffin_lim: empty spectrogram");
  }
  if (opt.n_fft <= 0 || opt.hop_length <= 0 || mag.n_bins != opt.n_fft / 2 + 1) {
    return Status::error(StatusCode::InvalidArg, "griffin_lim: n_bins must be n_fft/2+1");
  }
  if ((mag.n_fft > 0 && mag.n_fft != opt.n_fft) ||
      (mag.hop_length > 0 && mag.hop_length != opt.hop_length)) {
    return Status::error(StatusCode::InvalidArg,
                         "griffin_lim: opt framing differs from the spectrogram's");
  }
  if (gl.iterations < 0) {
    return Status::error(StatusCode::InvalidArg, "griffin_lim: bad iterations");
  }

  // The working complex spectrogram: given magnitudes plus the current
  // phase estimate. DC and Nyquist stay real (as for any real signal).
  ComplexSpectrogram spec;
  spec.n_frames = mag.n_frames;
  spec.n_bins = mag.n_bins;
  spec.hop_length = opt.hop_length;
  spec.n_fft = opt.n_fft;
  spec.win_length = opt.win_length;
  spec.window = opt.window;
  spec.center = opt.center;
  spec.source_format = mag.source_format;
  spec.source_format.num_channels = 1;
  const std::size_t count = static_cast<std::size_t>(mag.n_frames) * mag.n_bins;
  spec.re.assign(count, 0.f);
  spec.im.assign(count, 0.f);

  std::mt19937 gen(gl.seed);
  std::uniform_real_distribution<float> phase(-3.14159265358979323846f, 3.14159265358979323846f);
  for (int t = 0; t < mag.n_frames; ++t) {
    for (int k = 0; k < mag.n_bins; ++k) {
      const float m = mag.at(t, k);
      const bool real_bin = k == 0 || k == mag.n_bins - 1;
      const float phi = (real_bin || gl.seed == 0) ? 0.f : phase(gen);
      spec.re_at(t, k) = m * std::cos(phi);
      spec.im_at(t, k) = m * std::sin(phi);
    }
  }

  auto x = istft(spec);
  if (!x.ok()) {
    return x.status();
  }
  for (int it = 0; it < gl.iterations; ++it) {
    auto s = stft_complex(*x, opt);
    if (!s.ok()) {
      return s.status();
    }
    if (s->n_frames != mag.n_frames || s->n_bins != mag.n_bins) {
      return Status::error(StatusCode::InvalidArg, "griffin_lim: framing mismatch");
    }
    // Keep the phase the analysis found, put the target magnitudes back.
    for (std::size_t i = 0; i < count; ++i) {
      const float norm = std::sqrt(s->re[i] * s->re[i] + s->im[i] * s->im[i]);
      const float scale = norm > 0.f ? mag.data[i] / norm : 0.f;
      s->re[i] *= scale;
      s->im[i] *= scale;
    }
    x = istft(*s);
    if (!x.ok()) {
      return x.status();
    }
  }
  return x;
}

}  // namespace dsp
}  // namespace oa
