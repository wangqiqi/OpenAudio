#pragma once

#include <oa/core/core.hpp>

#include <vector>

namespace oa {
namespace features {

// Per-frame spectral descriptors computed from a magnitude Spectrogram
// (as produced by oa::dsp::stft). Each returns one value per frame; the
// sample rate and n_fft are taken from the spectrogram itself (with the
// same 16 kHz / (n_bins-1)*2 fallbacks as mel).

/// Spectral centroid in Hz: sum f(k)*|X(k)| / sum |X(k)|.
StatusOr<std::vector<float>> spectral_centroid(const Spectrogram& spec);

/// Spectral bandwidth (RMS spread around the centroid, p = 2), in Hz.
StatusOr<std::vector<float>> spectral_bandwidth(const Spectrogram& spec);

/// Roll-off frequency in Hz: smallest f(k) where the cumulative magnitude
/// reaches `percent` of the total.
StatusOr<std::vector<float>> spectral_rolloff(const Spectrogram& spec, float percent = 0.85f);

/// Spectral flatness in [0, 1]: geometric / arithmetic mean of the magnitudes.
/// ~1 sounds noise-like, ~0 sounds tonal.
StatusOr<std::vector<float>> spectral_flatness(const Spectrogram& spec);

/// Half-wave rectified spectral flux: sum of positive frame-to-frame
/// magnitude differences (frame 0 is 0). Onset-correlated.
StatusOr<std::vector<float>> spectral_flux(const Spectrogram& spec);

/// First-order time delta of a per-frame feature matrix (standard
/// regression over a +-width window, edges clamped). Typical for
/// MFCC deltas: delta(mfcc_feats, 2).
StatusOr<Spectrogram> delta(const Spectrogram& feats, int width = 2);

}  // namespace features
}  // namespace oa
