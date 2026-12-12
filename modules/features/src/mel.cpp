#include <oa/features/mel.hpp>

#include <oa/core/parallel.hpp>

#include "simd.hpp"

// AVX2 kernels below: x86 with GCC/Clang intrinsics (mirrors modules/dsp).
#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
#define OA_FEATURES_HAVE_AVX2 1
#include <immintrin.h>
#endif

#include <algorithm>
#include <cmath>
#include <vector>

namespace oa {
namespace features {
namespace {

float hz_to_mel(float hz) { return 2595.f * std::log10(1.f + hz / 700.f); }
float mel_to_hz(float mel) { return 700.f * (std::pow(10.f, mel / 2595.f) - 1.f); }

// Triangle filterbank in sparse form: mel m sums bins [start[m], stop[m])
// against the stored weights; every other bin contributes exactly zero, so
// the dense n_mels x n_bins matrix is never materialized.
StatusOr<MelFilterbank> build_mel_filterbank(int n_mels, int n_fft, int sample_rate, float fmin,
                                             float fmax) {
  if (n_mels <= 0 || n_fft <= 0 || sample_rate <= 0) {
    return Status::error(StatusCode::InvalidArg, "mel: bad n_mels/n_fft/sample_rate");
  }
  const int n_bins = n_fft / 2 + 1;
  if (fmax <= 0.f) {
    fmax = static_cast<float>(sample_rate) * 0.5f;
  }
  const float mel_min = hz_to_mel(fmin);
  const float mel_max = hz_to_mel(fmax);

  std::vector<float> mel_points(static_cast<std::size_t>(n_mels + 2));
  for (int i = 0; i < n_mels + 2; ++i) {
    const float m = mel_min + (mel_max - mel_min) * static_cast<float>(i) / static_cast<float>(n_mels + 1);
    mel_points[static_cast<std::size_t>(i)] = mel_to_hz(m);
  }

  std::vector<int> bins(static_cast<std::size_t>(n_mels + 2));
  for (int i = 0; i < n_mels + 2; ++i) {
    bins[static_cast<std::size_t>(i)] = static_cast<int>(std::floor(
        (n_fft + 1) * mel_points[static_cast<std::size_t>(i)] / static_cast<float>(sample_rate)));
    bins[static_cast<std::size_t>(i)] = std::min(std::max(bins[static_cast<std::size_t>(i)], 0), n_bins - 1);
  }

  MelFilterbank fb;
  fb.n_mels = n_mels;
  fb.n_fft = n_fft;
  fb.sample_rate = sample_rate;
  fb.start.resize(static_cast<std::size_t>(n_mels));
  fb.stop.resize(static_cast<std::size_t>(n_mels));
  fb.offset.resize(static_cast<std::size_t>(n_mels));
  for (int m = 0; m < n_mels; ++m) {
    const int left = bins[static_cast<std::size_t>(m)];
    const int center = bins[static_cast<std::size_t>(m + 1)];
    const int right = bins[static_cast<std::size_t>(m + 2)];
    fb.start[static_cast<std::size_t>(m)] = left;
    fb.stop[static_cast<std::size_t>(m)] = right;
    fb.offset[static_cast<std::size_t>(m)] = static_cast<int>(fb.weights.size());
    for (int k = left; k < center; ++k) {
      if (center != left) {
        fb.weights.push_back(static_cast<float>(k - left) / static_cast<float>(center - left));
      }
    }
    for (int k = center; k < right; ++k) {
      if (right != center) {
        fb.weights.push_back(static_cast<float>(right - k) / static_cast<float>(right - center));
      }
    }
  }
  return fb;
}

}  // namespace

#ifdef OA_FEATURES_HAVE_AVX2
namespace {

// AVX2 mel-apply kernels (private; dispatched by internal::simd_available()).
// The power row is elementwise, hence bit-identical to the scalar loop. The
// band dot accumulates four double lanes and reorders the scalar sum, so its
// result may differ by a few ulp — pinned by the consistency test in
// tests/unit/test_features.cpp.

/// row[k] = src[k] * src[k], eight bins per iteration.
__attribute__((target("avx2"))) void power_row_avx2(const float* src, float* row, int n) {
  int k = 0;
  for (; k + 8 <= n; k += 8) {
    const __m256 v = _mm256_loadu_ps(src + k);
    _mm256_storeu_ps(row + k, _mm256_mul_ps(v, v));
  }
  for (; k < n; ++k) {
    row[static_cast<std::size_t>(k)] = src[k] * src[k];
  }
}

/// Double-precision dot of one mel band, four bins per iteration. Only used
/// for bands at least 4 bins wide (one full vector) so the horizontal reduce
/// amortizes; narrower bands stay on the scalar loop (low mel edges are
/// narrow at small n_fft).
__attribute__((target("avx2"))) double mel_band_dot_avx2(const float* src, const float* w,
                                                         int n) {
  __m256d acc = _mm256_setzero_pd();
  int k = 0;
  for (; k + 4 <= n; k += 4) {
    const __m256d s = _mm256_cvtps_pd(_mm_loadu_ps(src + k));
    const __m256d v = _mm256_cvtps_pd(_mm_loadu_ps(w + k));
    acc = _mm256_add_pd(acc, _mm256_mul_pd(s, v));
  }
  __m128d half = _mm_add_pd(_mm256_castpd256_pd128(acc), _mm256_extractf128_pd(acc, 1));
  half = _mm_add_sd(half, _mm_unpackhi_pd(half, half));
  double out = _mm_cvtsd_f64(half);
  for (; k < n; ++k) {
    out += static_cast<double>(src[k]) * static_cast<double>(w[k]);
  }
  return out;
}

}  // namespace
#endif

StatusOr<MelFilterbank> makeMelFilterbank(int n_mels, int n_fft, int sample_rate, float fmin,
                                          float fmax) {
  return build_mel_filterbank(n_mels, n_fft, sample_rate, fmin, fmax);
}

StatusOr<Spectrogram> melFromSpectrogram(const Spectrogram& spec, const MelOptions& opt) {
  if (spec.n_frames <= 0 || spec.n_bins <= 0 || spec.data.empty()) {
    return Status::error(StatusCode::InvalidArg, "mel: empty spectrogram");
  }
  const int n_fft = spec.n_fft > 0 ? spec.n_fft : (spec.n_bins - 1) * 2;
  const int sr = spec.source_format.sample_rate > 0 ? spec.source_format.sample_rate : 16000;
  auto fb = makeMelFilterbank(opt.n_mels, n_fft, sr, opt.fmin, opt.fmax);
  if (!fb.ok()) {
    return fb.status();
  }
  return melFromSpectrogram(spec, *fb, opt.power, opt.log_mel);
}

StatusOr<Spectrogram> melFromSpectrogram(const Spectrogram& spec, const MelFilterbank& fb,
                                         bool power, bool log_mel) {
  if (spec.n_frames <= 0 || spec.n_bins <= 0 || spec.data.empty()) {
    return Status::error(StatusCode::InvalidArg, "mel: empty spectrogram");
  }
  if (fb.n_mels <= 0) {
    return Status::error(StatusCode::InvalidArg, "mel: bad filterbank");
  }
  const int expected_bins = fb.n_fft / 2 + 1;
  if (spec.n_bins != expected_bins) {
    return Status::error(StatusCode::InvalidArg,
                         "mel: spectrogram n_bins does not match n_fft/2+1 filterbank width");
  }
  const int n_bins = spec.n_bins;

  Spectrogram mel;
  mel.n_frames = spec.n_frames;
  mel.n_bins = fb.n_mels;
  mel.hop_length = spec.hop_length;
  mel.n_fft = fb.n_fft;
  mel.source_format = spec.source_format;
  mel.data.assign(static_cast<std::size_t>(mel.n_frames) * mel.n_bins, 0.f);

  // Frames are independent: per-thread power row, direct writes per row.
  // One SIMD decision per call; OA_DISABLE_SIMD is read there (tests flip it
  // between calls, never within one).
#ifdef OA_FEATURES_HAVE_AVX2
  const bool use_simd = internal::simd_available();
#else
  [[maybe_unused]] constexpr bool use_simd = false;
#endif
  oa::parallel_for(0, spec.n_frames, 16, [&](int fbegin, int fend) {
    static thread_local std::vector<float> row;
    row.resize(static_cast<std::size_t>(n_bins));
    for (int t = fbegin; t < fend; ++t) {
      const float* src = spec.ptr() + static_cast<std::size_t>(t) * n_bins;
      if (power) {
#ifdef OA_FEATURES_HAVE_AVX2
        if (use_simd) {
          power_row_avx2(src, row.data(), n_bins);
        } else
#endif
        {
          for (int k = 0; k < n_bins; ++k) {
            row[static_cast<std::size_t>(k)] = src[k] * src[k];
          }
        }
        src = row.data();
      }
      float* out_row = mel.ptr() + static_cast<std::size_t>(t) * fb.n_mels;
      for (int m = 0; m < fb.n_mels; ++m) {
        const int k0 = fb.start[static_cast<std::size_t>(m)];
        const int k1 = fb.stop[static_cast<std::size_t>(m)];
        const float* w = fb.weights.data() + fb.offset[static_cast<std::size_t>(m)];
        const int width = k1 - k0;
        double acc = 0.0;
#ifdef OA_FEATURES_HAVE_AVX2
        if (use_simd && width >= 4) {
          acc = mel_band_dot_avx2(src + k0, w, width);
        } else
#endif
        {
          for (int k = k0; k < k1; ++k) {
            acc += static_cast<double>(src[k]) * static_cast<double>(w[k - k0]);
          }
        }
        float out = static_cast<float>(acc);
        if (log_mel) {
          out = std::log(std::max(out, 1e-10f));
        }
        out_row[m] = out;
      }
    }
  });
  return mel;
}

StatusOr<Spectrogram> melSpectrogram(const AudioBuffer& input, const MelOptions& opt) {
  dsp::StftOptions stft_opt;
  stft_opt.n_fft = opt.n_fft;
  stft_opt.hop_length = opt.hop_length;
  stft_opt.win_length = opt.win_length;
  stft_opt.window = opt.window;
  stft_opt.center = opt.center;
  auto spec = dsp::stft(input, stft_opt);
  if (!spec.ok()) {
    return spec.status();
  }
  return melFromSpectrogram(*spec, opt);
}

}  // namespace features
}  // namespace oa
