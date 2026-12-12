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

StatusOr<Spectrogram> fbankFromSpectrogram(const Spectrogram& spec, int n_filters, float fmin,
                                           float fmax) {
  if (Status st = spec_check(spec, "fbank"); !st.ok()) {
    return st;
  }
  if (n_filters <= 0) {
    return Status::error(StatusCode::InvalidArg, "fbank: bad n_filters");
  }
  const int sr = spec_sample_rate(spec);
  if (fmax <= 0.f) {
    fmax = static_cast<float>(sr) * 0.5f;
  }

  // Linear-scale triangle centers, converted to bin indices the same way as
  // the mel filterbank (floor((n_fft+1)*f/sr), clipped).
  const int n_bins = spec.n_bins;
  std::vector<int> bins(static_cast<std::size_t>(n_filters + 2));
  for (int i = 0; i < n_filters + 2; ++i) {
    const float f =
        fmin + (fmax - fmin) * static_cast<float>(i) / static_cast<float>(n_filters + 1);
    int b = static_cast<int>(std::floor((spec_n_fft(spec) + 1) * f / static_cast<float>(sr)));
    bins[static_cast<std::size_t>(i)] = std::min(std::max(b, 0), n_bins - 1);
  }

  Spectrogram out;
  out.n_frames = spec.n_frames;
  out.n_bins = n_filters;
  out.hop_length = spec.hop_length;
  out.n_fft = spec.n_fft;
  out.source_format = spec.source_format;
  out.data.assign(static_cast<std::size_t>(out.n_frames) * n_filters, 0.f);

  // Sparse rows: filter m sums bins [bins[m], bins[m+2]) with the two-ramp
  // weights; identical application structure to the mel filterbank.
  for (int m = 0; m < n_filters; ++m) {
    const int left = bins[static_cast<std::size_t>(m)];
    const int center = bins[static_cast<std::size_t>(m + 1)];
    const int right = bins[static_cast<std::size_t>(m + 2)];
    for (int t = 0; t < spec.n_frames; ++t) {
      const float* row = spec_row(spec, t);
      double acc = 0.0;
      for (int k = left; k < center; ++k) {
        if (center != left) {
          acc += static_cast<double>(row[k]) *
                 (static_cast<double>(k - left) / static_cast<double>(center - left));
        }
      }
      for (int k = center; k < right; ++k) {
        if (right != center) {
          acc += static_cast<double>(row[k]) *
                 (static_cast<double>(right - k) / static_cast<double>(right - center));
        }
      }
      out.at(t, m) = static_cast<float>(acc);
    }
  }
  return out;
}

StatusOr<Spectrogram> power_to_db(const Spectrogram& spec, float amin, float top_db) {
  if (Status st = spec_check(spec, "power_to_db"); !st.ok()) {
    return st;
  }
  if (amin <= 0.f || top_db < 0.f) {
    return Status::error(StatusCode::InvalidArg, "power_to_db: bad amin/top_db");
  }
  Spectrogram out = spec;  // copies metadata; values rewritten below
  double ref_db = -1e300;
  for (float& v : out.data) {
    v = 10.f * std::log10(std::max(static_cast<double>(v), static_cast<double>(amin)));
    ref_db = std::max(ref_db, static_cast<double>(v));
  }
  // Reference the whole map to its maximum, then clamp to top_db below it.
  for (float& v : out.data) {
    v = static_cast<float>(static_cast<double>(v) - ref_db);
    if (top_db > 0.f) {
      v = std::max(v, -top_db);
    }
  }
  return out;
}

StatusOr<Spectrogram> db_to_power(const Spectrogram& spec) {
  if (Status st = spec_check(spec, "db_to_power"); !st.ok()) {
    return st;
  }
  Spectrogram out = spec;
  for (float& v : out.data) {
    v = std::pow(10.f, v / 10.f);
  }
  return out;
}

StatusOr<Spectrogram> cmvn(const Spectrogram& feats, bool variance_normalize, float eps) {
  if (Status st = spec_check(feats, "cmvn"); !st.ok()) {
    return st;
  }
  Spectrogram out;
  out.n_frames = feats.n_frames;
  out.n_bins = feats.n_bins;
  out.hop_length = feats.hop_length;
  out.n_fft = feats.n_fft;
  out.source_format = feats.source_format;
  out.data.assign(feats.data.size(), 0.f);
  for (int k = 0; k < feats.n_bins; ++k) {
    double mean = 0.0;
    for (int t = 0; t < feats.n_frames; ++t) {
      mean += feats.at(t, k);
    }
    mean /= static_cast<double>(feats.n_frames);
    double var = 0.0;
    for (int t = 0; t < feats.n_frames; ++t) {
      const double d = feats.at(t, k) - mean;
      var += d * d;
    }
    var /= static_cast<double>(feats.n_frames);
    const float shift = static_cast<float>(mean);
    const float scale = variance_normalize
                            ? static_cast<float>(1.0 / (std::sqrt(var) + static_cast<double>(eps)))
                            : 1.f;
    for (int t = 0; t < feats.n_frames; ++t) {
      out.at(t, k) = (feats.at(t, k) - shift) * scale;
    }
  }
  return out;
}

}  // namespace features
}  // namespace oa
