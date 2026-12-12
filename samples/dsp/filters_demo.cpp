// Filter family: rescue a tone from a high-frequency screech with an RBJ
// biquad, cross-check FIR vs FFT convolution, recover pitch by
// autocorrelation.
#include <oa/core/core.hpp>
#include <oa/dsp/dsp.hpp>

#include "common/sample_utils.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <utility>
#include <vector>

namespace {

template <typename T>
T expect(oa::StatusOr<T> result, const char* what) {
  if (!result.ok()) {
    std::cerr << what << ": " << result.status().message() << "\n";
    std::exit(1);
  }
  return std::move(*result);
}

double rms(const oa::AudioBuffer& b, int from, int to) {
  double e = 0.0;
  for (int i = from; i < to; ++i) {
    e += static_cast<double>(b.data()[i]) * b.data()[i];
  }
  return std::sqrt(e / std::max(1, to - from));
}

}  // namespace

int main() {
  using namespace oa;
  auto clean = samples::make_tone(16000, 0.5, 1000.f, 0.3f);
  auto screech = samples::make_tone(16000, 0.5, 6000.f, 0.3f);
  auto dirty = expect(add(clean, screech), "add");

  auto coeffs = expect(dsp::biquad_lowpass(16000.0, 1500.0), "biquad_lowpass");
  auto rescued = expect(dsp::apply_biquad(dirty, coeffs, 2), "apply_biquad");
  std::cout << "low-pass rescues the 1 kHz tone: rms " << rms(dirty, 2000, 7800) << " -> "
            << rms(rescued, 2000, 7800) << "\n";

  // FIR and FFT convolution agree on the same kernel.
  const std::vector<float> kernel{0.25f, 0.5f, 0.25f};
  auto via_fir = expect(dsp::apply_fir(clean, kernel), "apply_fir");
  auto via_fft = expect(dsp::fft_convolve(clean, kernel), "fft_convolve");
  double diff = 0.0;
  for (int i = 200; i < 7800; ++i) {
    diff = std::max(diff, static_cast<double>(std::fabs(via_fir.data()[i] - via_fft.data()[i])));
  }
  std::cout << "apply_fir vs fft_convolve max diff = " << diff << "\n";

  // Autocorrelation recovers the pitch of the rescued tone.
  std::vector<double> acf(static_cast<std::size_t>(rescued.num_frames()));
  dsp::real_autocorrelation(rescued.data(), rescued.num_frames(), rescued.num_frames() - 1,
                            acf.data());
  int best_lag = 8;
  double best_v = -1e30;
  for (int lag = 8; lag <= 200; ++lag) {
    if (acf[static_cast<std::size_t>(lag)] > best_v) {
      best_v = acf[static_cast<std::size_t>(lag)];
      best_lag = lag;
    }
  }
  std::cout << "autocorrelation peak lag=" << best_lag << " -> ~" << 16000.0 / best_lag
            << " Hz\n";
  return 0;
}
