#include <oa/dsp/stft.hpp>

#include "fft.hpp"

#include <algorithm>
#include <vector>

namespace oa {
namespace dsp {
namespace {

std::int64_t floordiv(std::int64_t a, std::int64_t b) {
  std::int64_t q = a / b;
  if ((a % b) != 0 && ((a < 0) != (b < 0))) {
    --q;
  }
  return q;
}

}  // namespace

StatusOr<StftStream> StftStream::create(const StftOptions& opt) {
  if (opt.n_fft <= 0 || opt.hop_length <= 0) {
    return Status::error(StatusCode::InvalidArg, "stft_stream: bad n_fft/hop");
  }
  const int win_length = opt.win_length > 0 ? opt.win_length : opt.n_fft;
  if (win_length > opt.n_fft) {
    return Status::error(StatusCode::InvalidArg, "stft_stream: win_length > n_fft");
  }
  StftStream s;
  s.opt_ = opt;
  s.win_length_ = win_length;
  s.n_bins_ = opt.n_fft / 2 + 1;
  s.window_ = make_window(win_length, opt.window);
  s.frame_buf_.assign(static_cast<std::size_t>(opt.n_fft), 0.f);
  // With center=true, the batch path pads n_fft/2 zeros in front, so the
  // first frame starts at a negative sample index.
  s.next_start_ = opt.center ? -(opt.n_fft / 2) : 0;
  s.use_dft_ = !internal::is_real_fft_size(opt.n_fft);
  return s;
}

Status StftStream::push(const float* samples, int n, Spectrogram* out) {
  if (n < 0 || (n > 0 && samples == nullptr) || out == nullptr) {
    return Status::error(StatusCode::InvalidArg, "stft_stream: bad args");
  }
  if (flushed_) {
    return Status::error(StatusCode::InvalidArg, "stft_stream: push after flush");
  }
  buffer_.insert(buffer_.end(), samples, samples + n);
  pushed_ += n;
  return emit(false, out);
}

Status StftStream::flush(Spectrogram* out) {
  if (out == nullptr) {
    return Status::error(StatusCode::InvalidArg, "stft_stream: bad args");
  }
  if (!flushed_) {
    flushed_ = true;
    // Tail padding, mirroring the batch path: with center=true the padded
    // signal is N + 2*(n_fft/2) long and frames stop at its end.
    const std::int64_t pad = opt_.center ? opt_.n_fft / 2 : 0;
    const std::int64_t total = pushed_ + 2 * pad;
    last_start_ = floordiv(total - win_length_, opt_.hop_length) * opt_.hop_length - pad;
  }
  return emit(true, out);
}

Status StftStream::emit(bool flushing, Spectrogram* out) {
  // Count newly completable frames first so *out grows in one resize.
  int ready = 0;
  for (std::int64_t s = next_start_;; s += opt_.hop_length, ++ready) {
    if (!flushing) {
      if (s + win_length_ > pushed_) {
        break;
      }
    } else if (s > last_start_) {
      break;
    }
  }
  if (ready == 0) {
    return Status::OK();
  }

  if (out->n_fft == 0) {
    out->n_fft = opt_.n_fft;
    out->hop_length = opt_.hop_length;
  }
  out->n_bins = n_bins_;
  out->data.insert(out->data.end(),
                   static_cast<std::size_t>(ready) * static_cast<std::size_t>(n_bins_), 0.f);

  // Workspace per thread, mirroring batch stft().
  static thread_local internal::RealFft tls_fft;
  static thread_local int tls_n = 0;
  if (!use_dft_ && tls_n != opt_.n_fft) {
    tls_fft.setup(opt_.n_fft);
    tls_n = opt_.n_fft;
  }

  float* rows = out->ptr() + static_cast<std::size_t>(out->n_frames) * n_bins_;
  for (int f = 0; f < ready; ++f) {
    const std::int64_t s = next_start_ + static_cast<std::int64_t>(f) * opt_.hop_length;
    const std::int64_t s_end = s + win_length_;
    std::fill(frame_buf_.begin(), frame_buf_.end(), 0.f);
    // Samples outside what was pushed (negative head pad, tail on flush)
    // are zero, exactly like the batch padding.
    const std::int64_t lo = std::max(s, static_cast<std::int64_t>(0));
    const std::int64_t hi = std::min(s_end, pushed_);
    for (std::int64_t i = lo; i < hi; ++i) {
      frame_buf_[static_cast<std::size_t>(i - s)] =
          buffer_[static_cast<std::size_t>(i - buffer_begin_)] *
          window_[static_cast<std::size_t>(i - s)];
    }
    float* row = rows + static_cast<std::size_t>(f) * n_bins_;
    if (use_dft_) {
      internal::dft_magnitude(frame_buf_.data(), opt_.n_fft, row);
    } else {
      tls_fft.magnitude(frame_buf_.data(), row);
    }
  }

  next_start_ += static_cast<std::int64_t>(ready) * opt_.hop_length;
  frames_emitted_ += ready;
  out->n_frames += ready;

  // Drop samples that can no longer contribute to any future frame.
  const std::int64_t keep = std::max(next_start_, static_cast<std::int64_t>(0));
  if (keep > buffer_begin_) {
    const std::size_t drop = static_cast<std::size_t>(
        std::min(keep - buffer_begin_, static_cast<std::int64_t>(buffer_.size())));
    buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<std::ptrdiff_t>(drop));
    buffer_begin_ += static_cast<std::int64_t>(drop);
  }
  return Status::OK();
}

StatusOr<IstftStream> IstftStream::create(int n_fft, int hop_length, int win_length,
                                          WindowType window, int sample_rate) {
  (void)sample_rate;
  if (n_fft < 2 || (n_fft & (n_fft - 1)) != 0) {
    return Status::error(StatusCode::InvalidArg, "istft_stream: n_fft must be a power of two");
  }
  if (hop_length <= 0 || win_length <= 0 || win_length > n_fft) {
    return Status::error(StatusCode::InvalidArg, "istft_stream: bad hop/win_length");
  }
  IstftStream s;
  s.n_fft_ = n_fft;
  s.hop_ = hop_length;
  s.win_ = win_length;
  s.n_bins_ = n_fft / 2 + 1;
  s.window_ = make_window(win_length, window);
  const std::size_t buffer_size = static_cast<std::size_t>(n_fft + hop_length);
  s.acc_.assign(buffer_size, 0.0);
  s.norm_.assign(buffer_size, 0.0);
  s.xre_.assign(static_cast<std::size_t>(s.n_bins_), 0.0);
  s.xim_.assign(static_cast<std::size_t>(s.n_bins_), 0.0);
  s.seg_.assign(static_cast<std::size_t>(n_fft), 0.0);
  return s;
}

Status IstftStream::emit_ready(std::vector<float>* out, bool flushing) {
  // Samples below the earliest position any future frame can touch are
  // final: that boundary is the next frame's start (t*hop with t = frames
  // pushed); flushing extends it through the last pushed frame's window
  // end ((frames-1)*hop + win). An empty stream flushes nothing.
  const std::int64_t end = flushing
      ? (frames_pushed_ > 0 ? (frames_pushed_ - 1) * hop_ + win_ : head_)
      : frames_pushed_ * hop_;
  if (end <= head_) {
    return Status::OK();
  }
  for (std::int64_t i = head_; i < end; ++i) {
    const std::size_t idx = static_cast<std::size_t>(i - head_);
    out->push_back(static_cast<float>(acc_[idx] / std::max(norm_[idx], 1e-12)));
  }
  const std::size_t drop = static_cast<std::size_t>(end - head_);
  acc_.erase(acc_.begin(), acc_.begin() + static_cast<std::ptrdiff_t>(drop));
  norm_.erase(norm_.begin(), norm_.begin() + static_cast<std::ptrdiff_t>(drop));
  // Keep the OLA window at a fixed size: erased head space becomes fresh
  // zeroed tail space (it is untouched by the next frame's overlap-add).
  acc_.resize(acc_.size() + drop, 0.0);
  norm_.resize(norm_.size() + drop, 0.0);
  head_ = end;
  return Status::OK();
}

Status IstftStream::push(const float* re_bins, const float* im_bins, std::vector<float>* out) {
  if (re_bins == nullptr || im_bins == nullptr || out == nullptr) {
    return Status::error(StatusCode::InvalidArg, "istft_stream: bad args");
  }
  if (flushed_) {
    return Status::error(StatusCode::InvalidArg, "istft_stream: push after flush");
  }
  static thread_local internal::RealFft tls_fft;
  static thread_local int tls_n = 0;
  if (tls_n != n_fft_) {
    tls_fft.setup(n_fft_);
    tls_n = n_fft_;
  }
  for (int k = 0; k < n_bins_; ++k) {
    xre_[static_cast<std::size_t>(k)] = re_bins[k];
    xim_[static_cast<std::size_t>(k)] = im_bins[k];
  }
  tls_fft.inverse(xre_.data(), xim_.data(), seg_.data());

  const std::int64_t base = frames_pushed_ * hop_ - head_;
  for (int i = 0; i < win_; ++i) {
    const std::size_t idx = static_cast<std::size_t>(base + i);
    const double w = window_[static_cast<std::size_t>(i)];
    acc_[idx] += w * seg_[static_cast<std::size_t>(i)];
    norm_[idx] += w * w;
  }
  ++frames_pushed_;
  return emit_ready(out, false);
}

Status IstftStream::flush(std::vector<float>* out) {
  if (out == nullptr) {
    return Status::error(StatusCode::InvalidArg, "istft_stream: bad args");
  }
  if (!flushed_) {
    flushed_ = true;
  }
  return emit_ready(out, true);
}

}  // namespace dsp
}  // namespace oa
