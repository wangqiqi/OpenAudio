#pragma once

#include <oa/core/core.hpp>

#include <vector>

namespace oa {
namespace dsp {

// Filter family: RBJ biquad designs, FIR application and FFT convolution.
// All functions process each channel independently and preserve length.

/// Normalized biquad coefficients (feedback denominator a0 == 1):
///   y[n] = b0*x[n] + b1*x[n-1] + b2*x[n-2] - a1*y[n-1] - a2*y[n-2]
struct BiquadCoeffs {
  double b0 = 1.0;
  double b1 = 0.0;
  double b2 = 0.0;
  double a1 = 0.0;
  double a2 = 0.0;
};

/// RBJ cookbook designs (Q: quality factor; gain_db for shelf/peaking only).
StatusOr<BiquadCoeffs> biquad_lowpass(double sample_rate, double cutoff_hz, double q = 0.707);
StatusOr<BiquadCoeffs> biquad_highpass(double sample_rate, double cutoff_hz, double q = 0.707);
StatusOr<BiquadCoeffs> biquad_bandpass(double sample_rate, double center_hz, double q = 0.707);
StatusOr<BiquadCoeffs> biquad_notch(double sample_rate, double center_hz, double q = 0.707);
StatusOr<BiquadCoeffs> biquad_peaking(double sample_rate, double center_hz, double q,
                                      double gain_db);
StatusOr<BiquadCoeffs> biquad_lowshelf(double sample_rate, double cutoff_hz, double gain_db);
StatusOr<BiquadCoeffs> biquad_highshelf(double sample_rate, double cutoff_hz, double gain_db);

/// Apply a biquad `stages` times in cascade (direct form II transposed,
/// per channel, forward in time).
StatusOr<AudioBuffer> apply_biquad(const AudioBuffer& input, const BiquadCoeffs& coeffs,
                                   int stages = 1);

/// Direct FIR convolution per channel, output length == input length
/// ('same', causal alignment).
StatusOr<AudioBuffer> apply_fir(const AudioBuffer& input, const std::vector<float>& taps);

/// FFT-based linear convolution per channel ('same', causal alignment).
/// O(n log n) — preferred when the kernel is long.
StatusOr<AudioBuffer> fft_convolve(const AudioBuffer& input, const std::vector<float>& kernel);

}  // namespace dsp
}  // namespace oa
