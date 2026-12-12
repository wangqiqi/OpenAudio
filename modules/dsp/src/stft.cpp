#include <oa/dsp/stft.hpp>

#include <oa/core/parallel.hpp>
#include <oa/dsp/mono.hpp>

#include "fft.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace oa {
namespace dsp {
namespace {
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

  // Mono mixdown and (optional) center padding share a single buffer, written
  // straight into its padded position — no intermediate mono copy.
  const int pad = opt.center ? opt.n_fft / 2 : 0;
  const int total = input.num_frames() + 2 * pad;
  std::vector<float> mono(static_cast<std::size_t>(total), 0.f);
  mix_to_mono_into(input, mono.data() + pad);

  const int n = total;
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

  // Frames are independent, so they run in parallel; each worker reuses its
  // own FFT workspace and frame buffer via thread-local storage.
  oa::parallel_for(0, n_frames, 8, [&](int fbegin, int fend) {
    static thread_local internal::RealFft tls_fft;
    static thread_local int tls_n = 0;
    static thread_local bool tls_use_dft = true;
    static thread_local std::vector<float> tls_frame;
    if (tls_n != opt.n_fft) {
      tls_use_dft = !tls_fft.setup(opt.n_fft);
      tls_frame.assign(static_cast<std::size_t>(opt.n_fft), 0.f);
      tls_n = opt.n_fft;
    }
    for (int f = fbegin; f < fend; ++f) {
      const int start = f * opt.hop_length;
      std::fill(tls_frame.begin(), tls_frame.end(), 0.f);
      for (int i = 0; i < win_length; ++i) {
        tls_frame[static_cast<std::size_t>(i)] =
            mono[static_cast<std::size_t>(start + i)] * window[static_cast<std::size_t>(i)];
      }
      // The transform writes straight into this frame's output row.
      float* row = spec.ptr() + static_cast<std::size_t>(f) * n_bins;
      if (tls_use_dft) {
        internal::dft_magnitude(tls_frame.data(), opt.n_fft, row);
      } else {
        tls_fft.magnitude(tls_frame.data(), row);
      }
    }
  });
  return spec;
}

}  // namespace dsp
}  // namespace oa
