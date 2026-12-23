#pragma once

#include <oa/core/core.hpp>
#include <oa/dsp/stft.hpp>

namespace oa {
namespace features {

// ─────────────────────────────────────────────────────────────────────────────
// Mel scale interop notes (public contract of this header)
// ─────────────────────────────────────────────────────────────────────────────
// The filterbank uses the HTK mel scale, mel(f) = 2595·log10(1 + f/700)
// (equivalently 1127·ln(1 + f/700)); band edges land on bins by
// floor((n_fft + 1)·f / sample_rate), clamped to [0, n_fft/2]. Triangles are
// unnormalized (unit peak, no area / "slaney" normalization). There is NO
// pre-emphasis and NO per-frame DC removal anywhere in the features path —
// the only front-end stages are the STFT window and the optional power /
// natural-log steps (MelOptions::power / log_mel; log floor 1e-10).
//
// Frame geometry (oa::dsp::stft): the default window is the symmetric Hann
// (denominator win_length - 1, so the endpoints are exactly zero), and
// center = true pads n_fft/2 zeros on BOTH sides. fmin = 0 starts the bank at
// DC; the kaldi / knf convention is 20 Hz. fmax = 0 means sample_rate/2.
//
// Known systematic differences against other ecosystems (identical audio and
// n_fft/hop will NOT yield identical matrices, by design):
//   - librosa: Slaney (Moore–Glasberg) mel scale with norm="slaney" area
//     normalization — different band edges, widths and per-band scaling.
//   - torchaudio: its MelScale is Slaney-based as well.
//   - kaldi-native-fbank (the ASR front end in modules/asr): same HTK scale
//     as here, but adds pre-emphasis 0.97, per-frame DC removal, a povey
//     window and a FLT_EPSILON log floor — see modules/asr/src/kaldi_fbank.h.
// The shared subset (filterbank weighting + natural log over the same power
// spectrum) is pinned by the interop golden in tests/unit/test_asr.cpp.

struct MelOptions {
  int n_fft = 512;
  int hop_length = 160;
  int win_length = 0;  // 0 => n_fft (forwarded to stft)
  dsp::WindowType window = dsp::WindowType::Hann;
  bool center = true;
  int n_mels = 80;
  float fmin = 0.f;  // 0 => DC (kaldi / knf convention is 20 Hz)
  float fmax = 0.f;  // 0 => sample_rate/2
  bool power = true;  // square the magnitudes before weighting
  bool log_mel = true;  // natural log of the weighted sum, floor 1e-10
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
