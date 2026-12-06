#include <oa/dsp/stft.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace oa {
namespace dsp {
namespace {

constexpr float kPi = 3.14159265358979323846f;

void dft_magnitude(const float* time, int n, float* mag_out) {
  // Real DFT magnitudes for bins 0..n/2
  const int n_bins = n / 2 + 1;
  for (int k = 0; k < n_bins; ++k) {
    double re = 0.0;
    double im = 0.0;
    for (int t = 0; t < n; ++t) {
      const double angle = -2.0 * 3.14159265358979323846 * static_cast<double>(k) *
                           static_cast<double>(t) / static_cast<double>(n);
      re += static_cast<double>(time[t]) * std::cos(angle);
      im += static_cast<double>(time[t]) * std::sin(angle);
    }
    mag_out[k] = static_cast<float>(std::sqrt(re * re + im * im));
  }
  (void)kPi;
}

}  // namespace

StatusOr<Spectrogram> stft(const AudioBuffer& input, const StftOptions& opt) {
  if (input.empty()) {
    return Status::error(StatusCode::InvalidArg, "stft: empty input");
  }
  if (opt.n_fft <= 0 || opt.hop_length <= 0) {
    return Status::error(StatusCode::InvalidArg, "stft: bad n_fft/hop");
  }

  const int win_length = opt.win_length > 0 ? opt.win_length : opt.n_fft;
  if (win_length > opt.n_fft) {
    return Status::error(StatusCode::InvalidArg, "stft: win_length > n_fft");
  }

  auto window = make_window(win_length, opt.window);

  // Mix to mono
  std::vector<float> mono(static_cast<std::size_t>(input.num_frames()), 0.f);
  const int ch = input.num_channels();
  const float* in = input.data();
  for (int i = 0; i < input.num_frames(); ++i) {
    float s = 0.f;
    for (int c = 0; c < ch; ++c) {
      s += in[i * ch + c];
    }
    mono[static_cast<std::size_t>(i)] = s / static_cast<float>(ch);
  }

  int pad = 0;
  if (opt.center) {
    pad = opt.n_fft / 2;
    std::vector<float> padded(mono.size() + static_cast<std::size_t>(2 * pad), 0.f);
    std::copy(mono.begin(), mono.end(), padded.begin() + pad);
    mono.swap(padded);
  }

  const int n = static_cast<int>(mono.size());
  if (n < win_length) {
    return Status::error(StatusCode::InvalidArg, "stft: signal shorter than window");
  }

  const int n_frames = 1 + (n - win_length) / opt.hop_length;
  const int n_bins = opt.n_fft / 2 + 1;

  Spectrogram spec;
  spec.n_frames = n_frames;
  spec.n_bins = n_bins;
  spec.hop_length = opt.hop_length;
  spec.n_fft = opt.n_fft;
  spec.source_format = input.format();
  spec.source_format.num_channels = 1;
  spec.data.assign(static_cast<std::size_t>(n_frames) * n_bins, 0.f);

  std::vector<float> frame(static_cast<std::size_t>(opt.n_fft), 0.f);
  std::vector<float> mag(static_cast<std::size_t>(n_bins), 0.f);

  for (int f = 0; f < n_frames; ++f) {
    const int start = f * opt.hop_length;
    std::fill(frame.begin(), frame.end(), 0.f);
    for (int i = 0; i < win_length; ++i) {
      frame[static_cast<std::size_t>(i)] =
          mono[static_cast<std::size_t>(start + i)] * window[static_cast<std::size_t>(i)];
    }
    dft_magnitude(frame.data(), opt.n_fft, mag.data());
    for (int b = 0; b < n_bins; ++b) {
      spec.at(f, b) = mag[static_cast<std::size_t>(b)];
    }
  }
  return spec;
}

}  // namespace dsp
}  // namespace oa
