#pragma once

#include <oa/core/core.hpp>
#include <oa/dsp/stft.hpp>

namespace oa {
namespace features {

struct MelOptions {
  int n_fft = 512;
  int hop_length = 160;
  int win_length = 0;  // 0 => n_fft (forwarded to stft)
  dsp::WindowType window = dsp::WindowType::Hann;
  bool center = true;
  int n_mels = 80;
  float fmin = 0.f;
  float fmax = 0.f;  // 0 => sample_rate/2
  bool power = true;  // power spectrogram before mel
  bool log_mel = true;
};

StatusOr<Spectrogram> melSpectrogram(const AudioBuffer& input, const MelOptions& opt = {});

/// Apply mel filterbank to an existing magnitude/power spectrogram.
StatusOr<Spectrogram> melFromSpectrogram(const Spectrogram& spec, const MelOptions& opt);

/// Sparse triangle mel filterbank: build once, apply to many spectrograms
/// (streaming / per-frame callers avoid rebuilding it on every call).
struct MelFilterbank {
  int n_mels = 0;
  int n_fft = 0;
  int sample_rate = 0;
  // Sparse rows: mel m sums bins [start[m], stop[m]) against the weights
  // slice beginning at offset[m].
  std::vector<int> start;
  std::vector<int> stop;
  std::vector<int> offset;
  std::vector<float> weights;
};

StatusOr<MelFilterbank> makeMelFilterbank(int n_mels, int n_fft, int sample_rate,
                                          float fmin = 0.f, float fmax = 0.f);

/// Apply a prebuilt filterbank (same power/log conventions as MelOptions).
StatusOr<Spectrogram> melFromSpectrogram(const Spectrogram& spec, const MelFilterbank& fb,
                                         bool power = true, bool log_mel = true);

}  // namespace features
}  // namespace oa
