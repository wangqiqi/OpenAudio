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

// Shared argument checks for the batch transforms (`who` prefixes messages).
Status check_options(const AudioBuffer& input, const StftOptions& opt, const char* who) {
  if (input.empty()) {
    return Status::error(StatusCode::InvalidArg, std::string(who) + ": empty input");
  }
  if (opt.n_fft <= 0 || opt.hop_length <= 0) {
    return Status::error(StatusCode::InvalidArg, std::string(who) + ": bad n_fft/hop");
  }
  if ((opt.win_length > 0 ? opt.win_length : opt.n_fft) > opt.n_fft) {
    return Status::error(StatusCode::InvalidArg, std::string(who) + ": win_length > n_fft");
  }
  return Status::OK();
}

// Center padding (when enabled) as leading/trailing zeros.
int pad_of(const StftOptions& opt) { return opt.center ? opt.n_fft / 2 : 0; }

// One channel of an interleaved buffer, padded like the mixdown.
std::vector<float> extract_channel_padded(const AudioBuffer& input, int channel, int pad) {
  const int n = input.num_frames();
  const int ch = input.num_channels();
  std::vector<float> mono(static_cast<std::size_t>(n + 2 * pad), 0.f);
  const float* in = input.data();
  float* out = mono.data() + pad;
  for (int i = 0; i < n; ++i) {
    out[i] = in[static_cast<std::size_t>(i) * ch + channel];
  }
  return mono;
}

// Both transforms below take a mono signal that already carries the center
// padding; stft()/stft_complex() feed it the channel mixdown, the
// per-channel variants one extracted channel per call.
StatusOr<Spectrogram> magnitude_from_mono(const std::vector<float>& mono, const StftOptions& opt,
                                          const std::vector<float>& window,
                                          const AudioFormat& source, const char* who) {
  const int win_length = static_cast<int>(window.size());
  const int n = static_cast<int>(mono.size());
  if (n < win_length) {
    return Status::error(StatusCode::InvalidArg,
                         std::string(who) + ": signal shorter than window");
  }

  const int n_frames = 1 + (n - win_length) / opt.hop_length;
  const int n_bins = opt.n_fft / 2 + 1;

  Spectrogram spec;
  spec.n_frames = n_frames;
  spec.n_bins = n_bins;
  spec.hop_length = opt.hop_length;
  spec.n_fft = opt.n_fft;
  spec.source_format = source;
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

StatusOr<ComplexSpectrogram> complex_from_mono(const std::vector<float>& mono, const StftOptions& opt,
                                               const std::vector<float>& window,
                                               const AudioFormat& source, const char* who) {
  const int win_length = static_cast<int>(window.size());
  const int n = static_cast<int>(mono.size());
  if (n < win_length) {
    return Status::error(StatusCode::InvalidArg,
                         std::string(who) + ": signal shorter than window");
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
  spec.source_format = source;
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


// Channel mixdown, padded like a single extracted channel.
std::vector<float> mixdown_padded(const AudioBuffer& input, int pad) {
  std::vector<float> mono(static_cast<std::size_t>(input.num_frames() + 2 * pad), 0.f);
  mix_to_mono_into(input, mono.data() + pad);
  return mono;
}

// Runs one of the transforms above on every channel of `input` in turn
// (serial over channels: each call already spreads its frames over
// parallel_for, and nesting is best avoided).
template <typename Spec, typename Transform>
StatusOr<std::vector<Spec>> per_channel(const AudioBuffer& input, const StftOptions& opt,
                                        const char* who, Transform transform) {
  if (Status st = check_options(input, opt, who); !st.ok()) {
    return st;
  }
  const auto window = make_window(opt.win_length > 0 ? opt.win_length : opt.n_fft, opt.window);
  const int pad = pad_of(opt);
  std::vector<Spec> out;
  out.reserve(static_cast<std::size_t>(input.num_channels()));
  for (int c = 0; c < input.num_channels(); ++c) {
    auto spec = transform(extract_channel_padded(input, c, pad), opt, window, input.format(), who);
    if (!spec.ok()) {
      return spec.status();
    }
    out.push_back(std::move(*spec));
  }
  return out;
}

}  // namespace

StatusOr<Spectrogram> stft(const AudioBuffer& input, const StftOptions& opt) {
  if (Status st = check_options(input, opt, "stft"); !st.ok()) {
    return st;
  }
  return magnitude_from_mono(mixdown_padded(input, pad_of(opt)), opt,
                             make_window(opt.win_length > 0 ? opt.win_length : opt.n_fft,
                                         opt.window),
                             input.format(), "stft");
}

StatusOr<ComplexSpectrogram> stft_complex(const AudioBuffer& input, const StftOptions& opt) {
  if (Status st = check_options(input, opt, "stft_complex"); !st.ok()) {
    return st;
  }
  return complex_from_mono(mixdown_padded(input, pad_of(opt)), opt,
                           make_window(opt.win_length > 0 ? opt.win_length : opt.n_fft,
                                       opt.window),
                           input.format(), "stft_complex");
}

StatusOr<std::vector<Spectrogram>> stft_channels(const AudioBuffer& input,
                                                 const StftOptions& opt) {
  return per_channel<Spectrogram>(input, opt, "stft", magnitude_from_mono);
}

StatusOr<std::vector<ComplexSpectrogram>> stft_complex_channels(const AudioBuffer& input,
                                                                const StftOptions& opt) {
  return per_channel<ComplexSpectrogram>(input, opt, "stft_complex", complex_from_mono);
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


StatusOr<AudioBuffer> istft_channels(const std::vector<ComplexSpectrogram>& channels) {
  if (channels.empty()) {
    return Status::error(StatusCode::InvalidArg, "istft_channels: no channels");
  }
  const ComplexSpectrogram& first = channels.front();
  for (const ComplexSpectrogram& spec : channels) {
    // One framing for all: the channels must stay sample-aligned.
    if (spec.n_frames != first.n_frames || spec.n_bins != first.n_bins ||
        spec.hop_length != first.hop_length || spec.n_fft != first.n_fft ||
        spec.win_length != first.win_length || spec.window != first.window ||
        spec.center != first.center) {
      return Status::error(StatusCode::InvalidArg, "istft_channels: framing mismatch");
    }
  }

  // Channels overlap-add independently, so they invert in parallel; each
  // istft() call keeps its own accumulators.
  std::vector<Status> status(static_cast<std::size_t>(channels.size()), Status::OK());
  std::vector<AudioBuffer> per(status.size());
  oa::parallel_for(0, static_cast<int>(channels.size()), 1, [&](int cb, int ce) {
    for (int c = cb; c < ce; ++c) {
      auto audio = istft(channels[static_cast<std::size_t>(c)]);
      if (audio.ok()) {
        per[static_cast<std::size_t>(c)] = std::move(*audio);
      } else {
        status[static_cast<std::size_t>(c)] = audio.status();
      }
    }
  });
  for (const Status& st : status) {
    if (!st.ok()) {
      return st;
    }
  }
  const int frames = per.front().num_frames();
  for (const AudioBuffer& ch : per) {
    if (ch.num_frames() != frames) {
      return Status::error(StatusCode::InvalidArg, "istft_channels: length mismatch");
    }
  }
  const int n_ch = static_cast<int>(per.size());
  AudioBuffer out(frames, AudioFormat{per.front().sample_rate(), n_ch});
  for (int c = 0; c < n_ch; ++c) {
    const float* src = per[static_cast<std::size_t>(c)].data();
    for (int i = 0; i < frames; ++i) {
      out.data()[static_cast<std::size_t>(i) * n_ch + c] = src[i];
    }
  }
  return out;
}

}  // namespace dsp
}  // namespace oa
