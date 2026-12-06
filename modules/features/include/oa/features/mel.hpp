#pragma once

#include <oa/core/core.hpp>
#include <oa/dsp/stft.hpp>

namespace oa {
namespace features {

struct MelOptions {
  int n_fft = 512;
  int hop_length = 160;
  int n_mels = 80;
  float fmin = 0.f;
  float fmax = 0.f;  // 0 => sample_rate/2
  bool power = true;  // power spectrogram before mel
  bool log_mel = true;
};

StatusOr<Spectrogram> melSpectrogram(const AudioBuffer& input, const MelOptions& opt = {});

/// Apply mel filterbank to an existing magnitude/power spectrogram.
StatusOr<Spectrogram> melFromSpectrogram(const Spectrogram& spec, const MelOptions& opt);

}  // namespace features
}  // namespace oa
