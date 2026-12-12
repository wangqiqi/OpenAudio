// Griffin-Lim: throw the phase away and rebuild audio from magnitudes
// alone. Reports how the spectral error falls with more iterations, writes
// the results for listening, and rebuilds a band-limited copy as a minimal
// "modify the magnitudes, then resynthesize" example.
#include <oa/audiocodecs/audiocodecs.hpp>
#include <oa/dsp/dsp.hpp>

#include "common/sample_utils.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>

namespace {

template <typename T>
T expect(oa::StatusOr<T> result, const char* what) {
  if (!result.ok()) {
    std::cerr << what << ": " << result.status().message() << "\n";
    std::exit(1);
  }
  return std::move(*result);
}

// Relative distance between |STFT(y)| and the target magnitudes.
double spectral_error(const oa::AudioBuffer& y, const oa::Spectrogram& target,
                      const oa::dsp::StftOptions& opt) {
  const auto got = expect(oa::dsp::stft(y, opt), "stft");
  double num = 0.0;
  double den = 0.0;
  for (std::size_t k = 0; k < target.data.size(); ++k) {
    const double d = static_cast<double>(got.data[k]) - target.data[k];
    num += d * d;
    den += static_cast<double>(target.data[k]) * target.data[k];
  }
  return std::sqrt(num / den);
}

}  // namespace

int main(int argc, char** argv) {
  using namespace oa;

  std::string path = samples::default_testdata("speech/sample-speech-short.wav");
  if (argc >= 2) {
    path = argv[1];
  }
  // The first second keeps the demo quick (32 rounds of stft + istft).
  auto loaded = expect(audiocodecs::read(path), "read");
  const int frames = std::min(loaded.num_frames(), loaded.sample_rate());
  const AudioBuffer audio = loaded.view(0, frames);
  std::cout << "audio: " << frames << " frames @ " << loaded.sample_rate() << " Hz\n";

  dsp::StftOptions opt;
  opt.n_fft = 512;
  opt.hop_length = 128;  // n_fft/4: the overlap Griffin-Lim wants
  const auto magnitudes = expect(dsp::stft(audio, opt), "stft");

  for (const int iterations : {0, 8, 32}) {
    dsp::GriffinLimOptions gl;
    gl.iterations = iterations;
    const auto rebuilt = expect(dsp::griffin_lim(magnitudes, opt, gl), "griffin_lim");
    std::cout << "iterations=" << iterations << ": spectral error "
              << spectral_error(rebuilt, magnitudes, opt) << ", " << rebuilt.num_frames()
              << " frames\n";
    if (iterations != 8) {
      const std::string out = samples::beside_exe(
          argv[0], ("oa_griffin_lim_it" + std::to_string(iterations) + ".wav").c_str());
      if (auto st = audiocodecs::write(out, rebuilt); !st.ok()) {
        std::cerr << "write " << out << ": " << st.message() << "\n";
        return 1;
      }
      std::cout << "  wrote " << out << "\n";
    }
  }

  // Resynthesis from edited magnitudes: keep the lowest 32 bands (~2 kHz at
  // 16 kHz with n_fft 512) and rebuild around the missing content.
  Spectrogram band_limited = magnitudes;
  for (int t = 0; t < band_limited.n_frames; ++t) {
    for (int k = 32; k < band_limited.n_bins; ++k) {
      band_limited.at(t, k) = 0.f;
    }
  }
  const auto narrow = expect(dsp::griffin_lim(band_limited, opt), "griffin_lim");
  const std::string out = samples::beside_exe(argv[0], "oa_griffin_lim_lowband.wav");
  if (auto st = audiocodecs::write(out, narrow); !st.ok()) {
    std::cerr << "write " << out << ": " << st.message() << "\n";
    return 1;
  }
  std::cout << "low-band magnitudes only -> " << out << " (spectral error vs the edited target: "
            << spectral_error(narrow, band_limited, opt) << ")\n";
  return 0;
}
