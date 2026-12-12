#include <oa/core/ops.hpp>

#include <algorithm>
#include <cmath>

namespace oa {
namespace {

Status layout_check(const AudioBuffer& a, const AudioBuffer& b, const char* who) {
  if (a.sample_rate() != b.sample_rate() || a.num_channels() != b.num_channels() ||
      a.num_frames() != b.num_frames()) {
    return Status::error(StatusCode::InvalidArg, std::string(who) + ": layout mismatch");
  }
  if (a.empty() || b.empty()) {
    return Status::error(StatusCode::InvalidArg, std::string(who) + ": empty input");
  }
  return Status::OK();
}

}  // namespace

StatusOr<AudioBuffer> add(const AudioBuffer& a, const AudioBuffer& b) {
  if (Status st = layout_check(a, b, "add"); !st.ok()) {
    return st;
  }
  AudioBuffer out(a.num_frames(), a.format());
  for (std::size_t i = 0; i < out.num_samples(); ++i) {
    out.data()[i] = a.data()[i] + b.data()[i];
  }
  return out;
}

StatusOr<AudioBuffer> mix_weighted(const AudioBuffer& a, float weight_a, const AudioBuffer& b,
                                   float weight_b) {
  if (Status st = layout_check(a, b, "mix_weighted"); !st.ok()) {
    return st;
  }
  AudioBuffer out(a.num_frames(), a.format());
  for (std::size_t i = 0; i < out.num_samples(); ++i) {
    out.data()[i] = weight_a * a.data()[i] + weight_b * b.data()[i];
  }
  return out;
}

StatusOr<AudioBuffer> concat(const AudioBuffer& a, const AudioBuffer& b) {
  if (a.empty() || b.empty()) {
    return Status::error(StatusCode::InvalidArg, "concat: empty input");
  }
  if (a.sample_rate() != b.sample_rate() || a.num_channels() != b.num_channels()) {
    return Status::error(StatusCode::InvalidArg, "concat: format mismatch");
  }
  AudioFormat fmt = a.format();
  AudioBuffer out(a.num_frames() + b.num_frames(), fmt);
  const std::size_t n_a = a.num_samples();
  std::copy(a.data(), a.data() + n_a, out.data());
  std::copy(b.data(), b.data() + b.num_samples(), out.data() + n_a);
  return out;
}

AudioBuffer reverse(const AudioBuffer& input) {
  AudioBuffer out(input.num_frames(), input.format());
  const int ch = input.num_channels();
  const int n = input.num_frames();
  for (int i = 0; i < n; ++i) {
    const float* src = input.data() + static_cast<std::size_t>(n - 1 - i) * ch;
    std::copy(src, src + ch, out.data() + static_cast<std::size_t>(i) * ch);
  }
  return out;
}

StatusOr<AudioBuffer> pad(const AudioBuffer& input, int head_frames, int tail_frames) {
  if (input.empty() || head_frames < 0 || tail_frames < 0) {
    return Status::error(StatusCode::InvalidArg, "pad: bad args");
  }
  AudioBuffer out(input.num_frames() + head_frames + tail_frames, input.format());
  const std::size_t head_samples = static_cast<std::size_t>(head_frames) * input.num_channels();
  std::copy(input.data(), input.data() + input.num_samples(), out.data() + head_samples);
  return out;
}

AudioBuffer clip(const AudioBuffer& input, float lo, float hi) {
  AudioBuffer out = input.clone();
  for (std::size_t i = 0; i < out.num_samples(); ++i) {
    out.data()[i] = std::min(std::max(out.data()[i], lo), hi);
  }
  return out;
}

StatusOr<AudioBuffer> normalize_peak(const AudioBuffer& input, float target) {
  if (input.empty() || target <= 0.f) {
    return Status::error(StatusCode::InvalidArg, "normalize_peak: bad args");
  }
  float peak = 0.f;
  for (std::size_t i = 0; i < input.num_samples(); ++i) {
    peak = std::max(peak, std::fabs(input.data()[i]));
  }
  AudioBuffer out = input.clone();
  if (peak > 1e-10f) {
    const float g = target / peak;
    for (std::size_t i = 0; i < out.num_samples(); ++i) {
      out.data()[i] *= g;
    }
  }
  return out;
}

StatusOr<AudioBuffer> normalize_rms(const AudioBuffer& input, float target_rms) {
  if (input.empty() || target_rms <= 0.f) {
    return Status::error(StatusCode::InvalidArg, "normalize_rms: bad args");
  }
  double energy = 0.0;
  for (std::size_t i = 0; i < input.num_samples(); ++i) {
    energy += static_cast<double>(input.data()[i]) * input.data()[i];
  }
  const double rms = std::sqrt(energy / static_cast<double>(input.num_samples()));
  if (rms <= 1e-12) {
    return Status::error(StatusCode::InvalidArg, "normalize_rms: silent input");
  }
  AudioBuffer out = input.clone();
  const float g = static_cast<float>(target_rms / rms);
  for (std::size_t i = 0; i < out.num_samples(); ++i) {
    out.data()[i] *= g;
  }
  return out;
}

StatusOr<AudioBuffer> quantize(const AudioBuffer& input, int bits) {
  if (input.empty()) {
    return Status::error(StatusCode::InvalidArg, "quantize: empty input");
  }
  if (bits != 8 && bits != 16 && bits != 24 && bits != 32) {
    return Status::error(StatusCode::InvalidArg, "quantize: bits must be 8/16/24/32");
  }
  AudioBuffer out = input.clone();
  if (bits == 32) {
    return out;
  }
  const double levels = static_cast<double>((1 << (bits - 1)) - 1);  // 127 / 32767 / 8388607
  for (std::size_t i = 0; i < out.num_samples(); ++i) {
    const double v = std::min(std::max(static_cast<double>(out.data()[i]), -1.0), 1.0);
    out.data()[i] = static_cast<float>(std::lrint(v * levels) / levels);
  }
  return out;
}

StatusOr<std::vector<AudioBuffer>> split_channels(const AudioBuffer& input) {
  if (input.empty()) {
    return Status::error(StatusCode::InvalidArg, "split_channels: empty input");
  }
  const int ch = input.num_channels();
  const int n = input.num_frames();
  std::vector<AudioBuffer> outs;
  outs.reserve(static_cast<std::size_t>(ch));
  for (int c = 0; c < ch; ++c) {
    outs.emplace_back(n, AudioFormat{input.sample_rate(), 1});
    for (int i = 0; i < n; ++i) {
      outs.back().data()[i] = input.data()[static_cast<std::size_t>(i) * ch + c];
    }
  }
  return outs;
}

StatusOr<AudioBuffer> merge_channels(const std::vector<AudioBuffer>& channels) {
  if (channels.empty()) {
    return Status::error(StatusCode::InvalidArg, "merge_channels: no channels");
  }
  const int n = channels[0].num_frames();
  const int sr = channels[0].sample_rate();
  for (const AudioBuffer& ch : channels) {
    if (ch.num_channels() != 1 || ch.num_frames() != n || ch.sample_rate() != sr || ch.empty()) {
      return Status::error(StatusCode::InvalidArg,
                           "merge_channels: channels must be mono with equal layout");
    }
  }
  AudioBuffer out(n, AudioFormat{sr, static_cast<int>(channels.size())});
  const int ch_count = static_cast<int>(channels.size());
  for (int c = 0; c < ch_count; ++c) {
    for (int i = 0; i < n; ++i) {
      out.data()[static_cast<std::size_t>(i) * ch_count + c] = channels[c].data()[i];
    }
  }
  return out;
}

StatusOr<AudioBuffer> convert_channels(const AudioBuffer& input, int target_channels) {
  if (input.empty() || target_channels <= 0) {
    return Status::error(StatusCode::InvalidArg, "convert_channels: bad args");
  }
  const int ch = input.num_channels();
  const int n = input.num_frames();
  if (ch == target_channels) {
    return input.clone();
  }
  if (target_channels == 1) {  // mean downmix
    AudioBuffer out(n, AudioFormat{input.sample_rate(), 1});
    for (int i = 0; i < n; ++i) {
      float s = 0.f;
      for (int c = 0; c < ch; ++c) {
        s += input.data()[static_cast<std::size_t>(i) * ch + c];
      }
      out.data()[i] = s / static_cast<float>(ch);
    }
    return out;
  }
  if (ch == 1) {  // channel copy
    AudioBuffer out(n, AudioFormat{input.sample_rate(), target_channels});
    for (int i = 0; i < n; ++i) {
      for (int c = 0; c < target_channels; ++c) {
        out.data()[static_cast<std::size_t>(i) * target_channels + c] = input.data()[i];
      }
    }
    return out;
  }
  return Status::error(StatusCode::InvalidArg,
                       "convert_channels: only N->1, 1->N and N->N are defined");
}

StatusOr<AudioBuffer> swap_stereo(const AudioBuffer& input) {
  if (input.empty()) {
    return Status::error(StatusCode::InvalidArg, "swap_stereo: empty input");
  }
  if (input.num_channels() != 2) {
    return Status::error(StatusCode::InvalidArg, "swap_stereo: input must be stereo");
  }
  AudioBuffer out = input.clone();
  for (std::size_t i = 0; i < out.num_samples(); i += 2) {
    std::swap(out.data()[i], out.data()[i + 1]);
  }
  return out;
}

}  // namespace oa
