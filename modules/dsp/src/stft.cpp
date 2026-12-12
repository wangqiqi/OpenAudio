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

StatusOr<std::vector<float>> prepare_mono_padded(const AudioBuffer& input,
                                                 const StftOptions& opt, int& total) {
  const int win_length = opt.win_length > 0 ? opt.win_length : opt.n_fft;
  if (win_length > opt.n_fft) {
    return Status::error(StatusCode::InvalidArg, "stft: win_length > n_fft");
  }
  const int pad = opt.center ? opt.n_fft / 2 : 0;
  total = input.num_frames() + 2 * pad;
  // Mono mixdown and (optional) center padding share a single buffer,
  // written straight into its padded position.
  std::vector<float> mono(static_cast<std::size_t>(total), 0.f);
  mix_to_mono_into(input, mono.data() + pad);
  return mono;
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

  int total = 0;
  auto mono_or = prepare_mono_padded(input, opt, total);
  if (!mono_or.ok()) {
    return mono_or.status();
  }
  const std::vector<float>& mono = *mono_or;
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

StatusOr<ComplexSpectrogram> stft_complex(const AudioBuffer& input, const StftOptions& opt) {
  if (input.empty()) {
    return Status::error(StatusCode::InvalidArg, "stft_complex: empty input");
  }
  if (opt.n_fft <= 0 || opt.hop_length <= 0) {
    return Status::error(StatusCode::InvalidArg, "stft_complex: bad n_fft/hop");
  }
  const int win_length = opt.win_length > 0 ? opt.win_length : opt.n_fft;
  if (win_length > opt.n_fft) {
    return Status::error(StatusCode::InvalidArg, "stft_complex: win_length > n_fft");
  }
  auto window = make_window(win_length, opt.window);

  int total = 0;
  auto mono_or = prepare_mono_padded(input, opt, total);
  if (!mono_or.ok()) {
    return mono_or.status();
  }
  const std::vector<float>& mono = *mono_or;
  const int n = total;
  if (n < win_length) {
    return Status::error(StatusCode::InvalidArg, "stft_complex: signal shorter than window");
  }

  const int n_frames = 1 + (n - win_length) / opt.hop_length;
  const int n_bins = opt.n_fft / 2 + 1;

  ComplexSpectrogram spec;
  spec.n_frames = n_frames;
  spec.n_bins = n_bins;
  spec.hop_length = opt.hop_length;
  spec.n_fft = opt.n_fft;
  spec.win_length = opt.win_length;
  spec.window = opt.window;
  spec.center = opt.center;
  spec.source_format = input.format();
  spec.source_format.num_channels = 1;
  const std::size_t count = static_cast<std::size_t>(n_frames) * n_bins;
  spec.re.assign(count, 0.f);
  spec.im.assign(count, 0.f);

  oa::parallel_for(0, n_frames, 8, [&](int fbegin, int fend) {
    static thread_local internal::RealFft tls_fft;
    static thread_local int tls_n = 0;
    static thread_local bool tls_use_dft = true;
    static thread_local std::vector<float> tls_frame;
    static thread_local std::vector<double> tls_re;
    static thread_local std::vector<double> tls_im;
    if (tls_n != opt.n_fft) {
      tls_use_dft = !tls_fft.setup(opt.n_fft);
      tls_frame.assign(static_cast<std::size_t>(opt.n_fft), 0.f);
      tls_re.assign(static_cast<std::size_t>(n_bins), 0.0);
      tls_im.assign(static_cast<std::size_t>(n_bins), 0.0);
      tls_n = opt.n_fft;
    }
    for (int f = fbegin; f < fend; ++f) {
      const int start = f * opt.hop_length;
      std::fill(tls_frame.begin(), tls_frame.end(), 0.f);
      for (int i = 0; i < win_length; ++i) {
        tls_frame[static_cast<std::size_t>(i)] =
            mono[static_cast<std::size_t>(start + i)] * window[static_cast<std::size_t>(i)];
      }
      float* re_row = spec.re.data() + static_cast<std::size_t>(f) * n_bins;
      float* im_row = spec.im.data() + static_cast<std::size_t>(f) * n_bins;
      if (tls_use_dft) {
        // DFT fallback: complex accumulation directly.
        for (int k = 0; k < n_bins; ++k) {
          double re = 0.0;
          double im = 0.0;
          for (int t = 0; t < opt.n_fft; ++t) {
            const double angle = -2.0 * 3.14159265358979323846 * static_cast<double>(k) *
                                 static_cast<double>(t) / static_cast<double>(opt.n_fft);
            re += static_cast<double>(tls_frame[static_cast<std::size_t>(t)]) * std::cos(angle);
            im += static_cast<double>(tls_frame[static_cast<std::size_t>(t)]) * std::sin(angle);
          }
          re_row[k] = static_cast<float>(re);
          im_row[k] = static_cast<float>(im);
        }
      } else {
        tls_fft.forward(tls_frame.data(), tls_re.data(), tls_im.data());
        for (int k = 0; k < n_bins; ++k) {
          re_row[k] = static_cast<float>(tls_re[static_cast<std::size_t>(k)]);
          im_row[k] = static_cast<float>(tls_im[static_cast<std::size_t>(k)]);
        }
      }
    }
  });
  return spec;
}

StatusOr<AudioBuffer> istft(const ComplexSpectrogram& spec) {
  if (spec.n_frames <= 0 || spec.n_bins <= 0 || spec.re.empty() ||
      spec.im.size() != spec.re.size()) {
    return Status::error(StatusCode::InvalidArg, "istft: empty spectrogram");
  }
  if (spec.n_fft <= 0 || spec.hop_length <= 0 || spec.n_bins != spec.n_fft / 2 + 1) {
    return Status::error(StatusCode::InvalidArg, "istft: bad dims");
  }
  const int win_length = spec.win_length > 0 ? spec.win_length : spec.n_fft;
  if (win_length > spec.n_fft) {
    return Status::error(StatusCode::InvalidArg, "istft: win_length > n_fft");
  }
  auto window = make_window(win_length, spec.window);
  const int pad = spec.center ? spec.n_fft / 2 : 0;
  // The synthesis window covers win_length samples per frame; frames only
  // contribute inside it, so the output ends at the last windowed sample.
  const int total = (spec.n_frames - 1) * spec.hop_length + win_length;
  const int out_len = total - 2 * pad;
  if (out_len <= 0) {
    return Status::error(StatusCode::InvalidArg, "istft: empty output");
  }

  internal::RealFft fft;
  if (!fft.setup(spec.n_fft)) {
    return Status::error(StatusCode::InvalidArg, "istft: n_fft must be a power of two");
  }

  std::vector<double> acc(static_cast<std::size_t>(total), 0.0);
  std::vector<double> norm(static_cast<std::size_t>(total), 0.0);
  std::vector<double> xre(static_cast<std::size_t>(spec.n_bins));
  std::vector<double> xim(static_cast<std::size_t>(spec.n_bins));
  std::vector<double> seg(static_cast<std::size_t>(spec.n_fft));

  // Serial on purpose: overlap-add taps are shared between adjacent frames.
  for (int f = 0; f < spec.n_frames; ++f) {
    for (int k = 0; k < spec.n_bins; ++k) {
      xre[static_cast<std::size_t>(k)] = spec.re_at(f, k);
      xim[static_cast<std::size_t>(k)] = spec.im_at(f, k);
    }
    fft.inverse(xre.data(), xim.data(), seg.data());
    const int start = f * spec.hop_length;
    for (int i = 0; i < win_length; ++i) {
      const double w = window[static_cast<std::size_t>(i)];
      acc[static_cast<std::size_t>(start + i)] += w * seg[static_cast<std::size_t>(i)];
      norm[static_cast<std::size_t>(start + i)] += w * w;
    }
  }

  AudioBuffer out(out_len, AudioFormat{spec.source_format.sample_rate > 0
                                           ? spec.source_format.sample_rate
                                           : 16000,
                                       1});
  for (int i = 0; i < out_len; ++i) {
    const double nrm = norm[static_cast<std::size_t>(pad + i)];
    out.data()[i] = static_cast<float>(acc[static_cast<std::size_t>(pad + i)] /
                                       std::max(nrm, 1e-12));
  }
  return out;
}

}  // namespace dsp
}  // namespace oa
