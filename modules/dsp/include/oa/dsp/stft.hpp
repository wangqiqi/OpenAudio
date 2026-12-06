#pragma once

#include <oa/core/core.hpp>
#include <oa/dsp/window.hpp>

namespace oa {
namespace dsp {

struct StftOptions {
  int n_fft = 512;
  int hop_length = 160;
  int win_length = 0;  // 0 => n_fft
  WindowType window = WindowType::Hann;
  bool center = true;
};

/// Magnitude STFT for mono (or mixes down to mono). Output bins = n_fft/2+1.
StatusOr<Spectrogram> stft(const AudioBuffer& input, const StftOptions& opt = {});

}  // namespace dsp
}  // namespace oa
