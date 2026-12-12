#include <oa/dsp/resample.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace oa {
namespace dsp {
namespace {

constexpr int kSincHalfTaps = 16;    // sinc zero-crossings per side (32 taps)
constexpr int kSincPhases = 512;     // sub-sample phases in the table
constexpr double kKaiserBeta = 8.6;  // ~-70 dB sidelobes

double bessel_i0(double x) {
  const double half = 0.5 * x;
  double sum = 1.0;
  double term = 1.0;
  for (int k = 1; k < 60; ++k) {
    term *= (half * half) / static_cast<double>(k * k);
    sum += term;
    if (term < 1e-12 * sum) {
      break;
    }
  }
  return sum;
}

// Table [phases][taps] of Kaiser-windowed sinc kernels for every fractional
// delay; each row is normalized so DC gain is exactly one. cutoff is in
// input-rate units (<= 0.5), so downsampling low-passes before decimation.
std::vector<float> make_sinc_table(int phases, int half_taps, double cutoff) {
  const int taps = 2 * half_taps;
  constexpr double kPi = 3.14159265358979323846;
  const double window_norm = 1.0 / bessel_i0(kKaiserBeta);
  std::vector<float> table(static_cast<std::size_t>(phases) * static_cast<std::size_t>(taps));
  for (int p = 0; p < phases; ++p) {
    const double d = static_cast<double>(p) / static_cast<double>(phases - 1);
    double row_sum = 0.0;
    for (int j = 0; j < taps; ++j) {
      const double t = static_cast<double>(j - half_taps + 1) - d;
      const double x = 2.0 * cutoff * t;
      double h;
      if (std::fabs(x) < 1e-12) {
        h = 2.0 * cutoff;
      } else {
        h = 2.0 * cutoff * std::sin(kPi * x) / (kPi * x);
      }
      const double w = t / static_cast<double>(half_taps);
      if (std::fabs(w) >= 1.0) {
        h = 0.0;
      } else {
        h *= bessel_i0(kKaiserBeta * std::sqrt(1.0 - w * w)) * window_norm;
      }
      table[static_cast<std::size_t>(p) * static_cast<std::size_t>(taps) +
            static_cast<std::size_t>(j)] = static_cast<float>(h);
      row_sum += h;
    }
    if (row_sum > 1e-9) {
      const float inv = static_cast<float>(1.0 / row_sum);
      for (int j = 0; j < taps; ++j) {
        table[static_cast<std::size_t>(p) * static_cast<std::size_t>(taps) +
              static_cast<std::size_t>(j)] *= inv;
      }
    }
  }
  return table;
}

// One sinc table per cutoff, so repeated calls with the same rate pair skip
// the (fairly expensive) table build. Thread-safe; tables are tiny and kept
// for the process lifetime.
const std::vector<float>& cached_sinc_table(double cutoff) {
  static std::mutex mu;
  static std::unordered_map<std::uint64_t, std::shared_ptr<const std::vector<float>>> cache;
  std::uint64_t key = 0;
  std::memcpy(&key, &cutoff, sizeof(key));
  {
    const std::lock_guard<std::mutex> lock(mu);
    const auto it = cache.find(key);
    if (it != cache.end()) {
      return *it->second;
    }
  }
  auto table = std::make_shared<const std::vector<float>>(
      make_sinc_table(kSincPhases, kSincHalfTaps, cutoff));
  const std::lock_guard<std::mutex> lock(mu);
  return *cache.emplace(key, std::move(table)).first->second;
}

}  // namespace

StatusOr<AudioBuffer> resample(const AudioBuffer& input, int target_sample_rate) {
  if (input.empty() || !input.format().valid()) {
    return Status::error(StatusCode::InvalidArg, "resample: empty input");
  }
  if (target_sample_rate <= 0) {
    return Status::error(StatusCode::InvalidArg, "resample: bad target rate");
  }
  if (target_sample_rate == input.sample_rate()) {
    return input.clone();
  }

  const int ch = input.num_channels();
  const double ratio =
      static_cast<double>(target_sample_rate) / static_cast<double>(input.sample_rate());
  const int out_frames =
      std::max(1, static_cast<int>(std::llround(static_cast<double>(input.num_frames()) * ratio)));

  AudioFormat fmt = input.format();
  fmt.sample_rate = target_sample_rate;
  AudioBuffer out(out_frames, fmt);

  const float* in = input.data();
  float* o = out.data();
  const int in_frames = input.num_frames();

  // Anti-aliasing: kernel cutoff tracks the lower Nyquist of the two rates.
  const double cutoff = 0.5 * std::min(1.0, ratio);
  const std::vector<float>& table = cached_sinc_table(cutoff);
  const int taps = 2 * kSincHalfTaps;

  for (int i = 0; i < out_frames; ++i) {
    const double pos = static_cast<double>(i) / ratio;
    const int n0 = static_cast<int>(std::floor(pos));
    const double frac = pos - static_cast<double>(n0);
    int phase = static_cast<int>(std::lround(frac * static_cast<double>(kSincPhases - 1)));
    phase = std::min(std::max(phase, 0), kSincPhases - 1);
    const float* row =
        table.data() + static_cast<std::size_t>(phase) * static_cast<std::size_t>(taps);
    // Taps whose input index idx = n0 + j - half + 1 lies inside the signal;
    // splitting the range removes the per-tap bounds check (same values, in
    // the same order, as the guarded loop).
    const int j_lo = std::max(0, kSincHalfTaps - 1 - n0);
    const int j_hi = std::min(taps, in_frames - n0 + kSincHalfTaps - 1);
    for (int c = 0; c < ch; ++c) {
      double acc = 0.0;
      for (int j = j_lo; j < j_hi; ++j) {
        acc += static_cast<double>(
                   in[static_cast<std::size_t>(n0 + j - kSincHalfTaps + 1) * ch + c]) *
               row[j];
      }
      o[i * ch + c] = static_cast<float>(acc);
    }
  }
  return out;
}

}  // namespace dsp
}  // namespace oa
