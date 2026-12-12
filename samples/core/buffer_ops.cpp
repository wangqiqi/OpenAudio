// Buffer operations: arithmetic/mixing, composition, channel transforms,
// Mat-style shared-storage ROI and frame-parallel work.
#include <oa/core/core.hpp>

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

}  // namespace

int main() {
  using namespace oa;
  auto voice = samples::make_tone(16000, 0.5, 440.f, 0.3f);
  auto hum = samples::make_tone(16000, 0.5, 60.f, 0.1f);

  // Arithmetic: a weighted mix keeps the tone dominant; clip() saturates.
  auto mixed = expect(mix_weighted(voice, 0.8f, hum, 0.2f), "mix_weighted");
  auto limited = clip(mixed, -0.4f, 0.4f);
  auto loud = expect(normalize_peak(limited, 0.9f), "normalize_peak");
  auto q = expect(quantize(loud, 16), "quantize");
  std::cout << "mix -> clip -> normalize -> 16-bit quantize: frames=" << q.num_frames() << "\n";

  // Composition: concat / reverse / pad.
  auto suite = expect(concat(voice, mixed), "concat");
  auto rev = reverse(voice);
  auto padded = expect(pad(voice, 100, 100), "pad");
  std::cout << "concat frames=" << suite.num_frames() << ", pad frames=" << padded.num_frames()
            << ", reversed[0]=" << rev.data()[0] << "\n";

  // Channel transforms: mono -> stereo -> swap -> back to mono.
  auto stereo = expect(convert_channels(voice, 2), "convert_channels up");
  auto swapped = expect(swap_stereo(stereo), "swap_stereo");
  auto mono = expect(convert_channels(swapped, 1), "convert_channels down");
  std::cout << "channels: " << stereo.num_channels() << " -> swap -> " << mono.num_channels()
            << "\n";

  // Mat-style ROI: writes through a shared view land in the parent.
  auto roi = voice.view_shared(100, 50);
  roi.apply_gain(0.f);
  double muted = 0.0;
  for (int i = 100; i < 150; ++i) {
    muted += std::fabs(voice.data()[i]);
  }
  std::cout << "ROI muted parent samples 100..150 (energy=" << muted << ")\n";

  // Frame-parallel work with an explicit worker count (default is serial).
  setNumThreads(4);
  std::vector<double> peak_of(10, 0.0);
  oa::parallel_for(0, 10, 1, [&](int b, int e) {
    for (int t = b; t < e; ++t) {
      const std::size_t start = static_cast<std::size_t>(t) * 800;
      double peak = 0.0;
      for (std::size_t i = 0; i < 800 && start + i < mixed.num_samples(); ++i) {
        peak = std::max(peak, static_cast<double>(std::fabs(mixed.data()[start + i])));
      }
      peak_of[static_cast<std::size_t>(t)] = peak;
    }
  });
  setNumThreads(1);
  std::cout << "parallel per-800-sample peaks: " << peak_of[0] << " " << peak_of[1] << " "
            << peak_of[2] << " ...\n";
  return 0;
}
