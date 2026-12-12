#include <oa/dsp/filters.hpp>

#include "simd.hpp"

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
#include <immintrin.h>
#endif

#include <oa/core/parallel.hpp>

#include "fft.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace oa {
namespace dsp {
namespace {

constexpr double kPi = 3.14159265358979323846;

StatusOr<BiquadCoeffs> normalize(const BiquadCoeffs& c, double a0) {
  if (std::fabs(a0) < 1e-12) {
    return Status::error(StatusCode::InvalidArg, "biquad: degenerate coefficients");
  }
  BiquadCoeffs out;
  out.b0 = c.b0 / a0;
  out.b1 = c.b1 / a0;
  out.b2 = c.b2 / a0;
  out.a1 = c.a1 / a0;
  out.a2 = c.a2 / a0;
  return out;
}

Status check_freqs(double sample_rate, double cutoff_hz, const char* who) {
  if (sample_rate <= 0.0 || cutoff_hz <= 0.0 || cutoff_hz >= sample_rate * 0.5) {
    return Status::error(StatusCode::InvalidArg,
                         std::string(who) + ": need 0 < cutoff < nyquist");
  }
  return Status::OK();
}

}  // namespace

StatusOr<BiquadCoeffs> biquad_lowpass(double sample_rate, double cutoff_hz, double q) {
  if (Status st = check_freqs(sample_rate, cutoff_hz, "biquad_lowpass"); !st.ok()) {
    return st;
  }
  if (q <= 0.0) {
    return Status::error(StatusCode::InvalidArg, "biquad_lowpass: q must be > 0");
  }
  const double w0 = kPi * 2.0 * cutoff_hz / sample_rate;
  const double cosw = std::cos(w0);
  const double alpha = std::sin(w0) / (2.0 * q);
  BiquadCoeffs c;
  c.b0 = (1.0 - cosw) / 2.0;
  c.b1 = 1.0 - cosw;
  c.b2 = c.b0;
  c.a1 = -2.0 * cosw;
  c.a2 = 1.0 - alpha;
  return normalize(c, 1.0 + alpha);
}

StatusOr<BiquadCoeffs> biquad_highpass(double sample_rate, double cutoff_hz, double q) {
  if (Status st = check_freqs(sample_rate, cutoff_hz, "biquad_highpass"); !st.ok()) {
    return st;
  }
  if (q <= 0.0) {
    return Status::error(StatusCode::InvalidArg, "biquad_highpass: q must be > 0");
  }
  const double w0 = kPi * 2.0 * cutoff_hz / sample_rate;
  const double cosw = std::cos(w0);
  const double alpha = std::sin(w0) / (2.0 * q);
  BiquadCoeffs c;
  c.b0 = (1.0 + cosw) / 2.0;
  c.b1 = -(1.0 + cosw);
  c.b2 = c.b0;
  c.a1 = -2.0 * cosw;
  c.a2 = 1.0 - alpha;
  return normalize(c, 1.0 + alpha);
}

StatusOr<BiquadCoeffs> biquad_bandpass(double sample_rate, double center_hz, double q) {
  if (Status st = check_freqs(sample_rate, center_hz, "biquad_bandpass"); !st.ok()) {
    return st;
  }
  if (q <= 0.0) {
    return Status::error(StatusCode::InvalidArg, "biquad_bandpass: q must be > 0");
  }
  const double w0 = kPi * 2.0 * center_hz / sample_rate;
  const double cosw = std::cos(w0);
  const double alpha = std::sin(w0) / (2.0 * q);
  BiquadCoeffs c;
  c.b0 = alpha;  // constant 0 dB peak gain variant
  c.b1 = 0.0;
  c.b2 = -alpha;
  c.a1 = -2.0 * cosw;
  c.a2 = 1.0 - alpha;
  return normalize(c, 1.0 + alpha);
}

StatusOr<BiquadCoeffs> biquad_notch(double sample_rate, double center_hz, double q) {
  if (Status st = check_freqs(sample_rate, center_hz, "biquad_notch"); !st.ok()) {
    return st;
  }
  if (q <= 0.0) {
    return Status::error(StatusCode::InvalidArg, "biquad_notch: q must be > 0");
  }
  const double w0 = kPi * 2.0 * center_hz / sample_rate;
  const double cosw = std::cos(w0);
  const double alpha = std::sin(w0) / (2.0 * q);
  BiquadCoeffs c;
  c.b0 = 1.0;
  c.b1 = -2.0 * cosw;
  c.b2 = 1.0;
  c.a1 = -2.0 * cosw;
  c.a2 = 1.0 - alpha;
  return normalize(c, 1.0 + alpha);
}

StatusOr<BiquadCoeffs> biquad_peaking(double sample_rate, double center_hz, double q,
                                      double gain_db) {
  if (Status st = check_freqs(sample_rate, center_hz, "biquad_peaking"); !st.ok()) {
    return st;
  }
  if (q <= 0.0) {
    return Status::error(StatusCode::InvalidArg, "biquad_peaking: q must be > 0");
  }
  const double w0 = kPi * 2.0 * center_hz / sample_rate;
  const double cosw = std::cos(w0);
  const double a = std::pow(10.0, gain_db / 40.0);
  const double alpha = std::sin(w0) / (2.0 * q);
  BiquadCoeffs c;
  c.b0 = 1.0 + alpha * a;
  c.b1 = -2.0 * cosw;
  c.b2 = 1.0 - alpha * a;
  c.a1 = -2.0 * cosw;
  c.a2 = 1.0 - alpha / a;
  return normalize(c, 1.0 + alpha / a);
}

StatusOr<BiquadCoeffs> biquad_lowshelf(double sample_rate, double cutoff_hz, double gain_db) {
  if (Status st = check_freqs(sample_rate, cutoff_hz, "biquad_lowshelf"); !st.ok()) {
    return st;
  }
  const double w0 = kPi * 2.0 * cutoff_hz / sample_rate;
  const double cosw = std::cos(w0);
  const double a = std::pow(10.0, gain_db / 40.0);
  const double sqrt_a = std::sqrt(a);
  const double alpha = std::sin(w0) / 2.0 * (sqrt_a + 1.0 / sqrt_a);
  BiquadCoeffs c;
  c.b0 = a * ((a + 1.0) - (a - 1.0) * cosw + 2.0 * sqrt_a * alpha);
  c.b1 = 2.0 * a * ((a - 1.0) - (a + 1.0) * cosw);
  c.b2 = a * ((a + 1.0) - (a - 1.0) * cosw - 2.0 * sqrt_a * alpha);
  c.a1 = -2.0 * ((a - 1.0) + (a + 1.0) * cosw);
  c.a2 = (a + 1.0) + (a - 1.0) * cosw - 2.0 * sqrt_a * alpha;
  return normalize(c, (a + 1.0) + (a - 1.0) * cosw + 2.0 * sqrt_a * alpha);
}

StatusOr<BiquadCoeffs> biquad_highshelf(double sample_rate, double cutoff_hz, double gain_db) {
  if (Status st = check_freqs(sample_rate, cutoff_hz, "biquad_highshelf"); !st.ok()) {
    return st;
  }
  const double w0 = kPi * 2.0 * cutoff_hz / sample_rate;
  const double cosw = std::cos(w0);
  const double a = std::pow(10.0, gain_db / 40.0);
  const double sqrt_a = std::sqrt(a);
  const double alpha = std::sin(w0) / 2.0 * (sqrt_a + 1.0 / sqrt_a);
  BiquadCoeffs c;
  c.b0 = a * ((a + 1.0) + (a - 1.0) * cosw + 2.0 * sqrt_a * alpha);
  c.b1 = -2.0 * a * ((a - 1.0) + (a + 1.0) * cosw);
  c.b2 = a * ((a + 1.0) + (a - 1.0) * cosw - 2.0 * sqrt_a * alpha);
  c.a1 = 2.0 * ((a - 1.0) - (a + 1.0) * cosw);
  c.a2 = (a + 1.0) - (a - 1.0) * cosw - 2.0 * sqrt_a * alpha;
  return normalize(c, (a + 1.0) - (a - 1.0) * cosw + 2.0 * sqrt_a * alpha);
}

StatusOr<AudioBuffer> apply_biquad(const AudioBuffer& input, const BiquadCoeffs& coeffs,
                                   int stages) {
  if (input.empty()) {
    return Status::error(StatusCode::InvalidArg, "apply_biquad: empty input");
  }
  if (stages < 1) {
    return Status::error(StatusCode::InvalidArg, "apply_biquad: stages must be >= 1");
  }
  AudioBuffer out = input.clone();
  const int ch = out.num_channels();
  const int n = out.num_frames();
  for (int stage = 0; stage < stages; ++stage) {
    // Direct form II transposed, per channel, forward in time.
    std::vector<double> z1(static_cast<std::size_t>(ch), 0.0);
    std::vector<double> z2(static_cast<std::size_t>(ch), 0.0);
    for (int i = 0; i < n; ++i) {
      for (int c = 0; c < ch; ++c) {
        const double x = out.data()[static_cast<std::size_t>(i) * ch + c];
        const double y = coeffs.b0 * x + z1[c];
        z1[c] = coeffs.b1 * x - coeffs.a1 * y + z2[c];
        z2[c] = coeffs.b2 * x - coeffs.a2 * y;
        out.data()[static_cast<std::size_t>(i) * ch + c] = static_cast<float>(y);
      }
    }
  }
  return out;
}

namespace {

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
/// Mono FIR with AVX2, four output samples per step, double accumulation
/// (the scalar path also accumulates in double, so the results stay within
/// rounding noise of each other). Tap-major: for tap j, out[i..i+3] +=
/// x[i-j..i+3-j] * taps[j].
__attribute__((target("avx2"))) void fir_mono_avx2(const float* x, int n, const float* taps, int k,
                                                  float* y) {
  const int first = k - 1;
  int i = 0;
  for (; i < first && i < n; ++i) {
    double acc = 0.0;
    for (int j = i; j >= 0; --j) {
      acc += static_cast<double>(x[j]) * taps[i - j];
    }
    y[i] = static_cast<float>(acc);
  }
  for (; i + 4 <= n; i += 4) {
    __m256d acc = _mm256_setzero_pd();
    for (int j = 0; j < k; ++j) {
      const __m256d xv = _mm256_cvtps_pd(_mm_loadu_ps(x + (i - j)));
      acc = _mm256_add_pd(acc, _mm256_mul_pd(xv, _mm256_set1_pd(static_cast<double>(taps[j]))));
    }
    _mm_storeu_ps(y + i, _mm256_cvtpd_ps(acc));
  }
  for (; i < n; ++i) {
    double acc = 0.0;
    const int lo = i - k + 1;
    for (int j = i; j >= lo; --j) {
      acc += static_cast<double>(x[j]) * taps[i - j];
    }
    y[i] = static_cast<float>(acc);
  }
}
#endif

}  // namespace

StatusOr<AudioBuffer> apply_fir(const AudioBuffer& input, const std::vector<float>& taps) {
  if (input.empty()) {
    return Status::error(StatusCode::InvalidArg, "apply_fir: empty input");
  }
  if (taps.empty()) {
    return Status::error(StatusCode::InvalidArg, "apply_fir: empty kernel");
  }
  const int ch = input.num_channels();
  const int n = input.num_frames();
  const int k = static_cast<int>(taps.size());
  AudioBuffer out(n, input.format());
#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
  // Mono and long enough to matter: the vector path, when the CPU has AVX2.
  if (ch == 1 && k >= 8 && n >= 32 && internal::simd_available()) {
    fir_mono_avx2(input.data(), n, taps.data(), k, out.data());
    return out;
  }
#endif
  oa::parallel_for(0, ch, 1, [&](int cb, int ce) {
    for (int c = cb; c < ce; ++c) {
      for (int i = 0; i < n; ++i) {
        double acc = 0.0;
        const int lo = std::max(0, i - k + 1);
        for (int j = i; j >= lo; --j) {
          acc += static_cast<double>(input.data()[static_cast<std::size_t>(j) * ch + c]) *
                 taps[static_cast<std::size_t>(i - j)];
        }
        out.data()[static_cast<std::size_t>(i) * ch + c] = static_cast<float>(acc);
      }
    }
  });
  return out;
}

StatusOr<AudioBuffer> fft_convolve(const AudioBuffer& input, const std::vector<float>& kernel) {
  if (input.empty()) {
    return Status::error(StatusCode::InvalidArg, "fft_convolve: empty input");
  }
  if (kernel.empty()) {
    return Status::error(StatusCode::InvalidArg, "fft_convolve: empty kernel");
  }
  const int ch = input.num_channels();
  const int n = input.num_frames();
  const int k = static_cast<int>(kernel.size());
  const int total = n + k - 1;
  int fft_n = 2;
  while (fft_n < total) {
    fft_n <<= 1;
  }
  const int bins = fft_n / 2 + 1;

  internal::RealFft fft;
  if (!fft.setup(fft_n)) {
    return Status::error(StatusCode::InvalidArg, "fft_convolve: bad fft size");
  }

  std::vector<float> xp(fft_n, 0.f);
  std::vector<float> hp(fft_n, 0.f);
  std::copy(kernel.begin(), kernel.end(), hp.begin());
  std::vector<double> xr(bins), xi(bins), hr(bins), hi(bins);
  fft.forward(hp.data(), hr.data(), hi.data());

  AudioBuffer out(n, input.format());
  std::vector<double> full(fft_n);
  std::vector<double> cr(bins), ci(bins);
  for (int c = 0; c < ch; ++c) {
    std::fill(xp.begin(), xp.end(), 0.f);
    for (int i = 0; i < n; ++i) {
      xp[i] = input.data()[static_cast<std::size_t>(i) * ch + c];
    }
    fft.forward(xp.data(), xr.data(), xi.data());
    for (int b = 0; b < bins; ++b) {
      cr[b] = xr[b] * hr[b] - xi[b] * hi[b];
      ci[b] = xr[b] * hi[b] + xi[b] * hr[b];
    }
    fft.inverse(cr.data(), ci.data(), full.data());
    // 'same' causal alignment, matching apply_fir: the first n samples of
    // the linear convolution are the causal partial sums.
    for (int i = 0; i < n; ++i) {
      out.data()[static_cast<std::size_t>(i) * ch + c] =
          static_cast<float>(full[static_cast<std::size_t>(i)]);
    }
  }
  return out;
}

}  // namespace dsp
}  // namespace oa
