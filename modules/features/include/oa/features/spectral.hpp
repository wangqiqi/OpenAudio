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

// --- ASR frontend helpers ---

/// Linear-scale triangular filterbank applied to a magnitude Spectrogram
/// (the non-mel sibling of melFromSpectrogram; fmin/fmax in Hz, 0 => sr/2).
StatusOr<Spectrogram> fbankFromSpectrogram(const Spectrogram& spec, int n_filters,
                                           float fmin = 0.f, float fmax = 0.f);

/// Convert magnitudes (or powers) to dB: 10*log10(max(v, amin)), referenced
/// to the maximum value of the map and clamped to `top_db` below it.
StatusOr<Spectrogram> power_to_db(const Spectrogram& spec, float amin = 1e-10f,
                                  float top_db = 80.f);

/// Inverse of power_to_db without the top_db clamp: 10^(db/10).
StatusOr<Spectrogram> db_to_power(const Spectrogram& spec);

/// Per-bin cepstral/feature normalization over time: subtract the mean and,
/// when `variance_normalize`, divide by the standard deviation (eps-guarded).
StatusOr<Spectrogram> cmvn(const Spectrogram& feats, bool variance_normalize = true,
                           float eps = 1e-6f);

}  // namespace features
}  // namespace oa
