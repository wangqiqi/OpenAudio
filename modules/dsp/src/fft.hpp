#pragma once

// Internal FFT support for oa::dsp — not part of the public API.
// Real-input radix-2 FFT via a half-length complex transform; the naive DFT
// in stft.cpp stays as the fallback for non-power-of-two sizes.

#include <cstddef>
#include <vector>

namespace oa {
namespace dsp {
namespace internal {

/// Naive real DFT magnitudes for bins 0..n/2 — fallback for sizes RealFft
/// cannot handle (non-power-of-two n_fft).
void dft_magnitude(const float* time, int n, float* mag_out);

/// True when RealFft can handle this size (power of two, >= 2).
bool is_real_fft_size(int n);

/// Reusable real FFT: setup once per size, then transform per frame.
class RealFft {
 public:
  /// Prepares twiddle and bit-reversal tables for a power-of-two size n >= 2.
  /// Returns false (and stays unusable) for any other size.
  bool setup(int n);

  /// Magnitude spectrum (bins 0..n/2) of n real samples.
  /// `time` must point to n floats, `mag_out` to n/2+1 floats.
  void magnitude(const float* time, float* mag_out);

  /// Complex spectrum (bins 0..n/2) of n real samples; re_out/im_out are
  /// n/2+1 doubles. Bins n/2+1..n-1 follow by Hermitian symmetry.
  void forward(const float* time, double* re_out, double* im_out);

  /// Linear autocorrelation via the power spectrum: given |X[k]|^2 for
  /// k = 0..n/2 of a length-n signal, writes c[lag] = sum_i x[i]*x[i+lag]
  /// for lag = 0..n/2-1 into time_out. Exact for a zero-padded input.
  void inverse_power(const double* power, double* time_out);

  /// Inverse real transform: given the complex spectrum bins X[0..n/2]
  /// (re_out/im_out of forward()), writes the n real samples back.
  /// The half-length spectrum is recovered by solving
  ///   X[k] = (1-iW)*Z[k] + (1+iW)*conj(Z[m-k])
  ///   conj(X[m-k]) = (1+iW)*Z[k] + (1-iW)*conj(Z[m-k])
  /// with W = e^{-2*pi*i*k/n} (Cramer: det = A^2 - B^2 = -4iW, never zero).
  void inverse(const double* xre, const double* xim, double* time_out);

 private:
  void transform(const float* time, double* re_out, double* im_out);

  int n_ = 0;
  int m_ = 0;  // n_ / 2
  std::vector<double> half_cos_, half_sin_;      // e^{+2*pi*i*j/m}, j < m/2
  std::vector<double> unpack_cos_, unpack_sin_;  // e^{-2*pi*i*k/n}, k <= m
  // Per-stage contiguous twiddles for the AVX2 butterfly path (see fft.cpp):
  // stage len (len >= 8) copies twiddle j*(m/len) into a dense array so the
  // kernel's loads are all contiguous; stage_off_[s] is the start of stage
  // len = 8 << s. Bit-identical copies of half_cos_/half_sin_ values.
  std::vector<double> stage_cos_, stage_sin_;
  std::vector<int> stage_off_;
  std::vector<int> bitrev_;                      // permutaton for m points
  std::vector<double> re_, im_;                  // half-length work buffers
  std::vector<double> spec_re_, spec_im_;        // full spectrum (m+1 bins)
};

}  // namespace internal
}  // namespace dsp
}  // namespace oa
