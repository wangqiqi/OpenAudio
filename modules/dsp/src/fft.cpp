#include "fft.hpp"

#include <oa/dsp/acf.hpp>

#include "simd.hpp"

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
#include <immintrin.h>
#endif

#include <algorithm>
#include <cmath>
#include <utility>

namespace oa {
namespace dsp {
namespace internal {

namespace {

constexpr double kTwoPi = 6.28318530717958647692;
constexpr double kPi = 3.14159265358979323846;

bool is_pow2(int n) { return n >= 2 && (n & (n - 1)) == 0; }

}  // namespace

bool is_real_fft_size(int n) { return is_pow2(n); }

namespace {

// In-place iterative Cooley-Tukey, decimation-in-time, using a precomputed
// bit-reversal permutation. tw_cos/tw_sin hold e^{+2*pi*i*j/m} for j < m/2;
// the butterfly uses the conjugate exponent e^{-2*pi*i*j/len}.
//
// When stage_cos/stage_sin/stage_off are provided (RealFft builds them for
// every stage with step >= 4), stages len >= 8 run through an AVX2 kernel:
// within a base the data pairs (base+j, base+j+step) are contiguous across j
// and the per-stage twiddle array is contiguous too, so every load is a
// vector load. The kernel performs the same elementwise IEEE operations in
// the same order as the scalar loop, so results are bit-identical. Stages
// len < 8 (step < 4) stay scalar: too few butterflies per twiddle to pay for
// a vector path. (SPRINT-02, TASK-003.)
#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
__attribute__((target("avx2"))) void butterfly_stage_avx2(double* re, double* im, int base, int step,
                                                          const double* twr, const double* twi) {
  int j = 0;
  for (; j + 4 <= step; j += 4) {
    const __m256d ar = _mm256_loadu_pd(re + base + j);
    const __m256d ai = _mm256_loadu_pd(im + base + j);
    const __m256d br = _mm256_loadu_pd(re + base + j + step);
    const __m256d bi = _mm256_loadu_pd(im + base + j + step);
    const __m256d wr = _mm256_loadu_pd(twr + j);
    const __m256d wi = _mm256_loadu_pd(twi + j);
    const __m256d vr = _mm256_sub_pd(_mm256_mul_pd(br, wr), _mm256_mul_pd(bi, wi));
    const __m256d vi = _mm256_add_pd(_mm256_mul_pd(br, wi), _mm256_mul_pd(bi, wr));
    // scalar reference: re[b] = re[a] - vr; re[a] += vr;  (b = base+j+step)
    _mm256_storeu_pd(re + base + j, _mm256_add_pd(ar, vr));
    _mm256_storeu_pd(im + base + j, _mm256_add_pd(ai, vi));
    _mm256_storeu_pd(re + base + j + step, _mm256_sub_pd(ar, vr));
    _mm256_storeu_pd(im + base + j + step, _mm256_sub_pd(ai, vi));
  }
  for (; j < step; ++j) {
    const double wr = twr[j], wi = twi[j];
    const double vr = re[base + j + step] * wr - im[base + j + step] * wi;
    const double vi = re[base + j + step] * wi + im[base + j + step] * wr;
    re[base + j + step] = re[base + j] - vr;
    im[base + j + step] = im[base + j] - vi;
    re[base + j] += vr;
    im[base + j] += vi;
  }
}
#endif

void complex_fft_inplace(double* re, double* im, int m, const std::vector<double>& tw_cos,
                         const std::vector<double>& tw_sin, const std::vector<int>& bitrev,
                         const std::vector<double>* stage_cos, const std::vector<double>* stage_sin,
                         const std::vector<int>* stage_off) {
  for (int i = 0; i < m; ++i) {
    const int j = bitrev[static_cast<std::size_t>(i)];
    if (i < j) {
      std::swap(re[i], re[j]);
      std::swap(im[i], im[j]);
    }
  }
#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
  const bool use_stage_simd =
      internal::simd_available() && stage_cos != nullptr && !stage_cos->empty();
#else
  const bool use_stage_simd = false;
#endif
  int simd_stage = 0;
  for (int len = 2; len <= m; len <<= 1) {
    const int step = len >> 1;
    const int stride = m / len;
#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
    if (use_stage_simd && len >= 8) {
      const int off = (*stage_off)[simd_stage];
      for (int base = 0; base < m; base += len) {
        butterfly_stage_avx2(re, im, base, step, stage_cos->data() + off, stage_sin->data() + off);
      }
      ++simd_stage;
      continue;
    }
#endif
    for (int base = 0; base < m; base += len) {
      for (int j = 0; j < step; ++j) {
        const std::size_t t = static_cast<std::size_t>(j) * static_cast<std::size_t>(stride);
        const double wr = tw_cos[t];
        const double wi = -tw_sin[t];
        const int a = base + j;
        const int b = a + step;
        const double vr = re[b] * wr - im[b] * wi;
        const double vi = re[b] * wi + im[b] * wr;
        re[b] = re[a] - vr;
        im[b] = im[a] - vi;
        re[a] += vr;
        im[a] += vi;
      }
    }
    if (len >= 8) {
      ++simd_stage;
    }
  }
}

// Bluestein chirp-z DFT magnitude for arbitrary n. The naive O(n^2) form in
// dft_magnitude() below is the bottleneck for non-power-of-two windows:
// whisper's 400-point frontend STFT runs ~35x slower than a comparable
// power-of-two FFT. Bluestein recasts the DFT as a linear convolution and
// evaluates it with complex FFTs of length L = next pow2 >= 2n-1, giving
// O(n log n):
//
//   X[k] = sum_m x[m] e^{-2 pi i k m / n}
//        = e^{-pi i k^2 / n} * sum_m [x[m] e^{-pi i m^2 / n}] * e^{+pi i (k-m)^2 / n}
//
// The inner sum is the convolution of a[m] = x[m]*chirp[m] with the even
// kernel b[j] = e^{+pi i j^2 / n} (b[-j] = b[j]), read off at k. Zero-padding
// both operands to L makes the circular convolution equal the linear one for
// k in [0, n). Since |e^{-pi i k^2 / n}| = 1, the magnitude is just |conv[k]|
// and the output chirp is not needed. The inverse transform is a forward FFT of
// the conjugated spectrum scaled by 1/L.
//
// Tables (input chirp, kernel spectrum, FFT twiddles, bit-reversal, AVX2 stage
// twiddles) are built once per n and cached thread-local. Frames are
// independent and run in parallel, so each worker builds its own copy once —
// the same pattern RealFft uses. Chirp angles are reduced mod 2n before the
// transcendental so large m^2 stays in a precisely representable range.
void bluestein_magnitude(const float* time, int n, float* mag_out) {
  const int n_bins = n / 2 + 1;

  int L = 1;
  while (L < 2 * n - 1) {
    L <<= 1;
  }

  static thread_local int tls_n = 0;
  static thread_local int tls_L = 0;
  static thread_local std::vector<double> tls_chirp_re, tls_chirp_im;  // e^{-pi i m^2/n}
  static thread_local std::vector<double> tls_bhat_re, tls_bhat_im;    // FFT_L(padded kernel)
  static thread_local std::vector<double> tls_tw_cos, tls_tw_sin;      // e^{+2 pi i j/L}, j < L/2
  static thread_local std::vector<int> tls_bitrev;                     // L-point bit reversal
  static thread_local std::vector<double> tls_stage_cos, tls_stage_sin;
  static thread_local std::vector<int> tls_stage_off;
  static thread_local std::vector<double> tls_a_re, tls_a_im;  // work buffers, length L
  static thread_local std::vector<double> tls_c_re, tls_c_im;

  if (tls_n != n) {
    tls_n = n;
    tls_L = L;

    // Input chirp; angle reduced mod 2n keeps the argument small and accurate.
    tls_chirp_re.assign(static_cast<std::size_t>(n), 0.0);
    tls_chirp_im.assign(static_cast<std::size_t>(n), 0.0);
    for (int m = 0; m < n; ++m) {
      const long long sq = static_cast<long long>(m) * static_cast<long long>(m);
      const int r = static_cast<int>(sq % (2 * n));
      const double angle = -kPi * static_cast<double>(r) / static_cast<double>(n);
      tls_chirp_re[static_cast<std::size_t>(m)] = std::cos(angle);
      tls_chirp_im[static_cast<std::size_t>(m)] = std::sin(angle);
    }

    // FFT twiddles and bit-reversal for length L, matching the convention
    // complex_fft_inplace expects (tw_* hold e^{+2 pi i j/L} for j < L/2).
    const std::size_t half = static_cast<std::size_t>(L) / 2;
    tls_tw_cos.assign(half, 0.0);
    tls_tw_sin.assign(half, 0.0);
    for (std::size_t j = 0; j < half; ++j) {
      const double angle = kTwoPi * static_cast<double>(j) / static_cast<double>(L);
      tls_tw_cos[j] = std::cos(angle);
      tls_tw_sin[j] = std::sin(angle);
    }

    tls_bitrev.assign(static_cast<std::size_t>(L), 0);
    {
      int bits = 0;
      for (int x = L; x > 1; x >>= 1) {
        ++bits;
      }
      for (int i = 0; i < L; ++i) {
        int r = 0;
        for (int b = 0; b < bits; ++b) {
          if (i & (1 << b)) {
            r |= 1 << (bits - 1 - b);
          }
        }
        tls_bitrev[static_cast<std::size_t>(i)] = r;
      }
    }

    // Per-stage contiguous twiddles for the AVX2 path (stages len >= 8),
    // mirroring RealFft::setup so the vector kernel stays bit-identical.
    tls_stage_cos.clear();
    tls_stage_sin.clear();
    tls_stage_off.clear();
    for (int len = 8; len <= L; len <<= 1) {
      tls_stage_off.push_back(static_cast<int>(tls_stage_cos.size()));
      const int step = len >> 1;
      const int tw_stride = L / len;
      for (int j = 0; j < step; ++j) {
        const std::size_t t = static_cast<std::size_t>(j) * static_cast<std::size_t>(tw_stride);
        tls_stage_cos.push_back(tls_tw_cos[t]);
        tls_stage_sin.push_back(-tls_tw_sin[t]);
      }
    }

    // Padded kernel b[j] = conj(chirp[j]) = e^{+pi i j^2/n} at [0, n), mirrored
    // at [L-n+1, L) because b is even; zero elsewhere. Precompute B = FFT_L(b).
    std::vector<double> b_re(static_cast<std::size_t>(L), 0.0);
    std::vector<double> b_im(static_cast<std::size_t>(L), 0.0);
    for (int m = 0; m < n; ++m) {
      const std::size_t mm = static_cast<std::size_t>(m);
      b_re[mm] = tls_chirp_re[mm];
      b_im[mm] = -tls_chirp_im[mm];
      if (m > 0) {
        b_re[static_cast<std::size_t>(L - m)] = tls_chirp_re[mm];
        b_im[static_cast<std::size_t>(L - m)] = -tls_chirp_im[mm];
      }
    }
    complex_fft_inplace(b_re.data(), b_im.data(), L, tls_tw_cos, tls_tw_sin, tls_bitrev,
                        &tls_stage_cos, &tls_stage_sin, &tls_stage_off);
    tls_bhat_re.assign(b_re.begin(), b_re.end());
    tls_bhat_im.assign(b_im.begin(), b_im.end());

    tls_a_re.assign(static_cast<std::size_t>(L), 0.0);
    tls_a_im.assign(static_cast<std::size_t>(L), 0.0);
    tls_c_re.assign(static_cast<std::size_t>(L), 0.0);
    tls_c_im.assign(static_cast<std::size_t>(L), 0.0);
  }

  // a[m] = x[m] * chirp[m], zero-padded to L.
  for (int m = 0; m < n; ++m) {
    const std::size_t mm = static_cast<std::size_t>(m);
    const double x = static_cast<double>(time[m]);
    tls_a_re[mm] = x * tls_chirp_re[mm];
    tls_a_im[mm] = x * tls_chirp_im[mm];
  }
  for (int m = n; m < L; ++m) {
    const std::size_t mm = static_cast<std::size_t>(m);
    tls_a_re[mm] = 0.0;
    tls_a_im[mm] = 0.0;
  }

  // A = FFT_L(a).
  complex_fft_inplace(tls_a_re.data(), tls_a_im.data(), L, tls_tw_cos, tls_tw_sin, tls_bitrev,
                      &tls_stage_cos, &tls_stage_sin, &tls_stage_off);

  // C = A .* B, then c = IFFT_L(C). Because |c[k]| = |FFT_L(conj(C))[k]| / L,
  // conjugate C and run one more forward FFT; the 1/L scale folds into the
  // magnitude below.
  for (int k = 0; k < L; ++k) {
    const std::size_t kk = static_cast<std::size_t>(k);
    const double ar = tls_a_re[kk], ai = tls_a_im[kk];
    const double br = tls_bhat_re[kk], bi = tls_bhat_im[kk];
    tls_c_re[kk] = ar * br - ai * bi;
    tls_c_im[kk] = -(ai * br + ar * bi);
  }
  complex_fft_inplace(tls_c_re.data(), tls_c_im.data(), L, tls_tw_cos, tls_tw_sin, tls_bitrev,
                      &tls_stage_cos, &tls_stage_sin, &tls_stage_off);

  const double inv_L = 1.0 / static_cast<double>(L);
  for (int k = 0; k < n_bins; ++k) {
    const std::size_t kk = static_cast<std::size_t>(k);
    const double re = tls_c_re[kk] * inv_L;
    const double im = tls_c_im[kk] * inv_L;
    mag_out[k] = static_cast<float>(std::sqrt(re * re + im * im));
  }
}

}  // namespace

void dft_magnitude(const float* time, int n, float* mag_out) {
  // Bluestein chirp-z for large non-power-of-two sizes: the naive O(n^2) loop
  // below is the bottleneck for windows like whisper's 400 points. Small
  // non-power-of-two sizes keep the simpler path (FFT setup overhead can exceed
  // the naive cost there, and the golden n_fft=100 case is pinned to it).
  if (n >= 128 && !is_pow2(n)) {
    bluestein_magnitude(time, n, mag_out);
    return;
  }
  const int n_bins = n / 2 + 1;
  // Twiddle table e^{-2*pi*i*j/n} for j in [0, n). The naive form recomputed a
  // cos/sin pair for every (k, t), i.e. O(n^2) transcendentals per frame; the
  // table reduces that to O(n) once per size. Indexing by (k*t) % n is exact
  // because e^{-2*pi*i*k*t/n} = e^{-2*pi*i*((k*t)%n)/n}; reducing the angle up
  // front also keeps the argument small, so this is at least as accurate as the
  // per-pair form (differences are floating-point rounding only). Cached per
  // thread per n, mirroring the RealFft workspace pattern in stft.cpp.
  static thread_local int tls_n = 0;
  static thread_local std::vector<double> tls_cos;
  static thread_local std::vector<double> tls_sin;
  if (tls_n != n) {
    tls_n = n;
    tls_cos.assign(static_cast<std::size_t>(n), 0.0);
    tls_sin.assign(static_cast<std::size_t>(n), 0.0);
    for (int j = 0; j < n; ++j) {
      const double angle = -kTwoPi * static_cast<double>(j) / static_cast<double>(n);
      tls_cos[j] = std::cos(angle);
      tls_sin[j] = std::sin(angle);
    }
  }
  for (int k = 0; k < n_bins; ++k) {
    double re = 0.0;
    double im = 0.0;
    int j = 0;  // (k * t) % n, advanced incrementally as t increases.
    for (int t = 0; t < n; ++t) {
      const double x = static_cast<double>(time[t]);
      re += x * tls_cos[j];
      im += x * tls_sin[j];
      j += k;
      if (j >= n) {
        j -= n;
      }
    }
    mag_out[k] = static_cast<float>(std::sqrt(re * re + im * im));
  }
}

bool RealFft::setup(int n) {
  if (!is_pow2(n)) {
    return false;
  }
  n_ = n;
  m_ = n / 2;

  const std::size_t half = static_cast<std::size_t>(m_) / 2;
  half_cos_.resize(half);
  half_sin_.resize(half);
  for (std::size_t j = 0; j < half; ++j) {
    const double angle = kTwoPi * static_cast<double>(j) / static_cast<double>(m_);
    half_cos_[j] = std::cos(angle);
    half_sin_[j] = std::sin(angle);
  }

  const std::size_t unpack_count = static_cast<std::size_t>(m_) + 1;
  unpack_cos_.resize(unpack_count);
  unpack_sin_.resize(unpack_count);
  for (std::size_t k = 0; k < unpack_count; ++k) {
    const double angle = kTwoPi * static_cast<double>(k) / static_cast<double>(n_);
    unpack_cos_[k] = std::cos(angle);
    unpack_sin_[k] = std::sin(angle);
  }

  // Per-stage contiguous twiddles for the AVX2 butterfly path (see
  // complex_fft_inplace): stage len touches twiddle index j*(m/len); copying
  // those exact doubles into a dense per-stage array keeps the kernel
  // bit-identical while making every load contiguous. Only stages with
  // step >= 4 (len >= 8) get a table.
  stage_cos_.clear();
  stage_sin_.clear();
  stage_off_.clear();
  for (int len = 8; len <= m_; len <<= 1) {
    stage_off_.push_back(static_cast<int>(stage_cos_.size()));
    const int step = len >> 1;
    const int tw_stride = m_ / len;
    for (int j = 0; j < step; ++j) {
      const std::size_t t = static_cast<std::size_t>(j) * static_cast<std::size_t>(tw_stride);
      stage_cos_.push_back(half_cos_[t]);
      stage_sin_.push_back(-half_sin_[t]);
    }
  }

  bitrev_.assign(static_cast<std::size_t>(m_), 0);
  if (m_ > 1) {
    int bits = 0;
    for (int x = m_; x > 1; x >>= 1) {
      ++bits;
    }
    for (int i = 0; i < m_; ++i) {
      int r = 0;
      for (int b = 0; b < bits; ++b) {
        if (i & (1 << b)) {
          r |= 1 << (bits - 1 - b);
        }
      }
      bitrev_[static_cast<std::size_t>(i)] = r;
    }
  }

  re_.assign(static_cast<std::size_t>(m_), 0.0);
  im_.assign(static_cast<std::size_t>(m_), 0.0);
  spec_re_.assign(unpack_count, 0.0);
  spec_im_.assign(unpack_count, 0.0);
  return true;
}

void RealFft::transform(const float* time, double* re_out, double* im_out) {
  // Pack (x[2i], x[2i+1]) into one m-point complex signal.
  for (int i = 0; i < m_; ++i) {
    re_[static_cast<std::size_t>(i)] = static_cast<double>(time[2 * i]);
    im_[static_cast<std::size_t>(i)] = static_cast<double>(time[2 * i + 1]);
  }
  complex_fft_inplace(re_.data(), im_.data(), m_, half_cos_, half_sin_, bitrev_, &stage_cos_,
                      &stage_sin_, &stage_off_);

  // k=0 and k=m: X0 = Re(Z0) + Im(Z0), Xm = Re(Z0) - Im(Z0).
  spec_re_[0] = re_[0] + im_[0];
  spec_im_[0] = 0.0;
  spec_re_[static_cast<std::size_t>(m_)] = re_[0] - im_[0];
  spec_im_[static_cast<std::size_t>(m_)] = 0.0;

  // X[k] = E[k] + e^{-2*pi*i*k/n} * O[k], with
  // E[k] = (Z[k] + conj(Z[m-k])) / 2 and O[k] = (Z[k] - conj(Z[m-k])) / (2i).
  for (int k = 1; k < m_; ++k) {
    const std::size_t kk = static_cast<std::size_t>(k);
    const double zr = re_[static_cast<std::size_t>(m_ - k)];
    const double zi = -im_[static_cast<std::size_t>(m_ - k)];
    const double e_re = 0.5 * (re_[kk] + zr);
    const double e_im = 0.5 * (im_[kk] + zi);
    const double o_re = 0.5 * (im_[kk] - zi);
    const double o_im = -0.5 * (re_[kk] - zr);
    const double wr = unpack_cos_[kk];
    const double wi = -unpack_sin_[kk];
    spec_re_[kk] = e_re + (wr * o_re - wi * o_im);
    spec_im_[kk] = e_im + (wr * o_im + wi * o_re);
  }

  if (re_out != spec_re_.data()) {
    for (int k = 0; k <= m_; ++k) {
      re_out[k] = spec_re_[static_cast<std::size_t>(k)];
    }
  }
  if (im_out != spec_im_.data()) {
    for (int k = 0; k <= m_; ++k) {
      im_out[k] = spec_im_[static_cast<std::size_t>(k)];
    }
  }
}

void RealFft::forward(const float* time, double* re_out, double* im_out) {
  transform(time, re_out, im_out);
}

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
namespace {
/// |X| for four bins at a time (double squares, float result).
__attribute__((target("avx2"))) void magnitude_avx2(const double* re, const double* im, float* out,
                                                    int n) {
  int k = 0;
  for (; k + 4 <= n; k += 4) {
    const __m256d r = _mm256_loadu_pd(re + k);
    const __m256d i = _mm256_loadu_pd(im + k);
    const __m256d m =
        _mm256_sqrt_pd(_mm256_add_pd(_mm256_mul_pd(r, r), _mm256_mul_pd(i, i)));
    _mm_storeu_ps(out + k, _mm256_cvtpd_ps(m));
  }
  for (; k < n; ++k) {
    out[k] = static_cast<float>(std::sqrt(re[k] * re[k] + im[k] * im[k]));
  }
}

}  // namespace
#endif

void RealFft::magnitude(const float* time, float* mag_out) {
  transform(time, spec_re_.data(), spec_im_.data());
#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
  if (simd_available()) {
    magnitude_avx2(spec_re_.data(), spec_im_.data(), mag_out, m_ + 1);
    return;
  }
#endif
  for (int k = 0; k <= m_; ++k) {
    const std::size_t kk = static_cast<std::size_t>(k);
    mag_out[k] = static_cast<float>(
        std::sqrt(spec_re_[kk] * spec_re_[kk] + spec_im_[kk] * spec_im_[kk]));
  }
}

void RealFft::inverse_power(const double* power, double* time_out) {
  // c[q] = IDFT_n(|X|^2)[q] (the linear autocorrelation), avoiding an
  // n-point transform. Split DFT_n(H) by even/odd k: with the Hermitian
  // symmetry of H, h_e[i] = H[2i] and h_o[i] = H[2i+1] are real sequences;
  // z = h_e + i*h_o; Z = DFT_m(z); unpack E' = DFT_m(h_e), O' = DFT_m(h_o)
  // from Z; then G[q] = E'[q] + W_n^q O'[q] = n * c[n-q], so
  // c[q] = Re(G[q]) / n for q = 0..m-1.
  const int n = n_;
  const int m = m_;
  // Strided (2i / 2i+1) reads with a reversed wrap-around past m/2: gather
  // or deinterleave shuffles cost more than they save, so this prepass stays
  // scalar. The unpack below was tried with AVX2 too (reverse Z[m-q] into a
  // forward-read buffer, then a 4-lane kernel): measured 0.95-1.02x vs scalar
  // at n_fft 512/1024/2048 — the FFTs dominate this path and the extra pass
  // plus dispatch ate the kernel gain, so it stays scalar (SPRINT-02
  // retro, TASK-002).
  for (int i = 0; i < m; ++i) {
    const std::size_t ii = static_cast<std::size_t>(i);
    const int e_idx = 2 * i;
    const int o_idx = 2 * i + 1;
    re_[ii] = (e_idx <= m) ? power[static_cast<std::size_t>(e_idx)]
                           : power[static_cast<std::size_t>(n - e_idx)];
    im_[ii] = (o_idx <= m) ? power[static_cast<std::size_t>(o_idx)]
                           : power[static_cast<std::size_t>(n - o_idx)];
  }
  complex_fft_inplace(re_.data(), im_.data(), m_, half_cos_, half_sin_, bitrev_, &stage_cos_,
                      &stage_sin_, &stage_off_);

  for (int q = 0; q < m; ++q) {
    const std::size_t qq = static_cast<std::size_t>(q);
    // (m - q) % m without the runtime modulus: q == 0 maps to itself.
    const std::size_t qm = (q == 0) ? 0 : static_cast<std::size_t>(m - q);
    const double a = re_[qq], b = im_[qq];  // Z[q]
    const double c = re_[qm], d = im_[qm];  // Z[m-q]
    const double e_re = 0.5 * (a + c);
    const double o_re = 0.5 * (b + d);
    const double o_im = 0.5 * (c - a);
    const double uc = unpack_cos_[qq], us = unpack_sin_[qq];  // W^q = uc - i*us
    const double g_re = e_re + (uc * o_re + us * o_im);
    time_out[q] = g_re / static_cast<double>(n);
  }
}

void RealFft::inverse(const double* xre, const double* xim, double* time_out) {
  // Recover the half-length spectrum Z[0..m-1] from the full-spectrum bins
  // X[0..m] by solving, per k,
  //   (1-iW) * Z[k]      + (1+iW) * conj(Z[m-k]) =  2*X[k]
  //   (1+iW) * Z[k]      + (1-iW) * conj(Z[m-k]) =  2*conj(X[m-k])
  // with W = e^{-2*pi*i*k/n}; det = (1-iW)^2 - (1+iW)^2 = -4iW (never 0).
  for (int k = 0; k < m_; ++k) {
    const std::size_t kk = static_cast<std::size_t>(k);
    const std::size_t km = static_cast<std::size_t>(m_ - k);
    const double wr = unpack_cos_[kk], wi = -unpack_sin_[kk];  // W
    const double Ar = 1.0 + wi, Ai = -wr;                      // A = 1 - iW
    const double Br = 1.0 - wi, Bi = wr;                       // B = 1 + iW
    const double xr = xre[kk], xi = xim[kk];
    const double yr = xre[km], yi = xim[km];
    const double cyr = yr, cyi = -yi;  // conj(X[m-k])

    const double xar = xr * Ar - xi * Ai, xai = xr * Ai + xi * Ar;
    const double ybr = cyr * Br - cyi * Bi, ybi = cyr * Bi + cyi * Br;
    const double nr = 2.0 * (xar - ybr), ni = 2.0 * (xai - ybi);
    const double dr = Ar * Ar - Ai * Ai - (Br * Br - Bi * Bi);
    const double di = 2.0 * (Ar * Ai) - 2.0 * (Br * Bi);
    const double d2 = dr * dr + di * di;
    re_[kk] = (nr * dr + ni * di) / d2;
    im_[kk] = (ni * dr - nr * di) / d2;
  }

  // Inverse m-point complex FFT of Z: conjugate, forward FFT, conjugate, /m.
  for (int i = 0; i < m_; ++i) {
    im_[static_cast<std::size_t>(i)] = -im_[static_cast<std::size_t>(i)];
  }
  complex_fft_inplace(re_.data(), im_.data(), m_, half_cos_, half_sin_, bitrev_, &stage_cos_,
                      &stage_sin_, &stage_off_);
  const double inv_m = 1.0 / static_cast<double>(m_);
  for (int i = 0; i < m_; ++i) {
    time_out[2 * i] = re_[static_cast<std::size_t>(i)] * inv_m;
    time_out[2 * i + 1] = -im_[static_cast<std::size_t>(i)] * inv_m;
  }
}

}  // namespace internal

void real_autocorrelation(const float* x, int n, int max_lag, double* c_out) {
  if (n <= 0 || max_lag < 0 || x == nullptr || c_out == nullptr) {
    return;
  }
  int fft_n = 2;
  while (fft_n < n + max_lag) {
    fft_n <<= 1;
  }

  static thread_local internal::RealFft tls_fft;
  static thread_local int tls_fft_n = 0;
  static thread_local std::vector<float> tls_padded;
  static thread_local std::vector<double> tls_re, tls_im, tls_pow, tls_acf;
  if (tls_fft_n != fft_n) {
    tls_fft.setup(fft_n);
    tls_padded.assign(static_cast<std::size_t>(fft_n), 0.f);
    tls_re.resize(static_cast<std::size_t>(fft_n) / 2 + 1);
    tls_im.resize(static_cast<std::size_t>(fft_n) / 2 + 1);
    tls_pow.resize(static_cast<std::size_t>(fft_n) / 2 + 1);
    tls_acf.resize(static_cast<std::size_t>(fft_n) / 2);
    tls_fft_n = fft_n;
  }

  // The padding past n must be zero for the transform to be linear rather
  // than circular. The buffer is shared by every caller on this thread, so a
  // previous call with a larger n would otherwise leave samples behind.
  std::fill(tls_padded.begin() + n, tls_padded.end(), 0.f);
  std::copy(x, x + n, tls_padded.begin());
  tls_fft.forward(tls_padded.data(), tls_re.data(), tls_im.data());
  const int bins = fft_n / 2 + 1;
  for (int k = 0; k < bins; ++k) {
    tls_pow[static_cast<std::size_t>(k)] =
        tls_re[static_cast<std::size_t>(k)] * tls_re[static_cast<std::size_t>(k)] +
        tls_im[static_cast<std::size_t>(k)] * tls_im[static_cast<std::size_t>(k)];
  }
  tls_fft.inverse_power(tls_pow.data(), tls_acf.data());
  for (int lag = 0; lag <= max_lag; ++lag) {
    c_out[lag] = tls_acf[static_cast<std::size_t>(lag)];
  }
}

}  // namespace dsp
}  // namespace oa
