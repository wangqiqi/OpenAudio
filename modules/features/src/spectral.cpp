#include <oa/features/spectral.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace oa {
namespace features {
namespace {

constexpr float kEps = 1e-12f;

Status spec_check(const Spectrogram& spec, const char* who) {
  if (spec.n_frames <= 0 || spec.n_bins <= 0 || spec.data.empty()) {
    return Status::error(StatusCode::InvalidArg, std::string(who) + ": empty spectrogram");
  }
  return Status::OK();
}

int spec_sample_rate(const Spectrogram& spec) {
  return spec.source_format.sample_rate > 0 ? spec.source_format.sample_rate : 16000;
}

int spec_n_fft(const Spectrogram& spec) {
  return spec.n_fft > 0 ? spec.n_fft : (spec.n_bins - 1) * 2;
}

const float* spec_row(const Spectrogram& spec, int t) {
  return spec.ptr() + static_cast<std::size_t>(t) * spec.n_bins;
}

}  // namespace

StatusOr<std::vector<float>> spectral_centroid(const Spectrogram& spec) {
  if (Status st = spec_check(spec, "spectral_centroid"); !st.ok()) {
    return st;
  }
  const float bin_hz = static_cast<float>(spec_sample_rate(spec)) / static_cast<float>(spec_n_fft(spec));
  std::vector<float> out(static_cast<std::size_t>(spec.n_frames), 0.f);
  for (int t = 0; t < spec.n_frames; ++t) {
    const float* row = spec_row(spec, t);
    double num = 0.0;
    double den = 0.0;
    for (int k = 0; k < spec.n_bins; ++k) {
      num += static_cast<double>(k) * row[k];
      den += row[k];
    }
    out[static_cast<std::size_t>(t)] =
        den > kEps ? static_cast<float>(num / den) * bin_hz : 0.f;
  }
  return out;
}

StatusOr<std::vector<float>> spectral_bandwidth(const Spectrogram& spec) {
  if (Status st = spec_check(spec, "spectral_bandwidth"); !st.ok()) {
    return st;
  }
  const float bin_hz = static_cast<float>(spec_sample_rate(spec)) / static_cast<float>(spec_n_fft(spec));
  auto centroid = spectral_centroid(spec);
  if (!centroid.ok()) {
    return centroid.status();
  }
  std::vector<float> out(static_cast<std::size_t>(spec.n_frames), 0.f);
  for (int t = 0; t < spec.n_frames; ++t) {
    const float* row = spec_row(spec, t);
    const double c_hz = (*centroid)[static_cast<std::size_t>(t)] / bin_hz;
    double num = 0.0;
    double den = 0.0;
    for (int k = 0; k < spec.n_bins; ++k) {
      const double d = static_cast<double>(k) - c_hz;
      num += d * d * row[k];
      den += row[k];
    }
    out[static_cast<std::size_t>(t)] =
        den > kEps ? static_cast<float>(std::sqrt(num / den)) * bin_hz : 0.f;
  }
  return out;
}

StatusOr<std::vector<float>> spectral_rolloff(const Spectrogram& spec, float percent) {
  if (Status st = spec_check(spec, "spectral_rolloff"); !st.ok()) {
    return st;
  }
  if (percent <= 0.f || percent > 1.f) {
    return Status::error(StatusCode::InvalidArg, "spectral_rolloff: percent in (0, 1]");
  }
  const float bin_hz = static_cast<float>(spec_sample_rate(spec)) / static_cast<float>(spec_n_fft(spec));
  std::vector<float> out(static_cast<std::size_t>(spec.n_frames), 0.f);
  for (int t = 0; t < spec.n_frames; ++t) {
    const float* row = spec_row(spec, t);
    double total = 0.0;
    for (int k = 0; k < spec.n_bins; ++k) {
      total += row[k];
    }
    const double target = total * static_cast<double>(percent);
    double acc = 0.0;
    int k = 0;
    for (; k < spec.n_bins; ++k) {
      acc += row[k];
      if (acc >= target) {
        break;
      }
    }
    out[static_cast<std::size_t>(t)] = static_cast<float>(std::min(k, spec.n_bins - 1)) * bin_hz;
  }
  return out;
}

StatusOr<std::vector<float>> spectral_flatness(const Spectrogram& spec) {
  if (Status st = spec_check(spec, "spectral_flatness"); !st.ok()) {
    return st;
  }
  std::vector<float> out(static_cast<std::size_t>(spec.n_frames), 0.f);
  for (int t = 0; t < spec.n_frames; ++t) {
    const float* row = spec_row(spec, t);
    double log_sum = 0.0;
    double sum = 0.0;
    for (int k = 0; k < spec.n_bins; ++k) {
      log_sum += std::log(static_cast<double>(row[k]) + kEps);
      sum += row[k];
    }
    const double n = static_cast<double>(spec.n_bins);
    const double geo = std::exp(log_sum / n);
    const double ari = sum / n;
    out[static_cast<std::size_t>(t)] =
        ari > kEps ? static_cast<float>(std::min(1.0, geo / ari)) : 0.f;
  }
  return out;
}

StatusOr<std::vector<float>> spectral_flux(const Spectrogram& spec) {
  if (Status st = spec_check(spec, "spectral_flux"); !st.ok()) {
    return st;
  }
  std::vector<float> out(static_cast<std::size_t>(spec.n_frames), 0.f);
  for (int t = 1; t < spec.n_frames; ++t) {
    const float* cur = spec_row(spec, t);
    const float* prev = spec_row(spec, t - 1);
    double sum = 0.0;
    for (int k = 0; k < spec.n_bins; ++k) {
      const double d = static_cast<double>(cur[k]) - prev[k];
      if (d > 0.0) {
        sum += d;
      }
    }
    out[static_cast<std::size_t>(t)] = static_cast<float>(sum);
  }
  return out;
}

StatusOr<Spectrogram> delta(const Spectrogram& feats, int width) {
  if (Status st = spec_check(feats, "delta"); !st.ok()) {
    return st;
  }
  if (width < 1) {
    return Status::error(StatusCode::InvalidArg, "delta: width must be >= 1");
  }
  double norm = 0.0;
  for (int l = -width; l <= width; ++l) {
    norm += static_cast<double>(l) * l;
  }
  Spectrogram out;
  out.n_frames = feats.n_frames;
  out.n_bins = feats.n_bins;
  out.hop_length = feats.hop_length;
  out.n_fft = feats.n_fft;
  out.source_format = feats.source_format;
  out.data.assign(static_cast<std::size_t>(feats.n_frames) * feats.n_bins, 0.f);
  for (int t = 0; t < feats.n_frames; ++t) {
    for (int k = 0; k < feats.n_bins; ++k) {
      double acc = 0.0;
      for (int l = -width; l <= width; ++l) {
        const int tt = std::min(std::max(t + l, 0), feats.n_frames - 1);
        acc += static_cast<double>(l) * feats.at(tt, k);
      }
      out.at(t, k) = static_cast<float>(acc / norm);
    }
  }
  return out;
}

}  // namespace features
}  // namespace oa
