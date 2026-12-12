#pragma once

#include <oa/core/status.hpp>
#include <oa/core/types.hpp>

#include <vector>

namespace oa {

// Buffer-level operations — the audio counterparts of image arithmetic,
// composition and channel transforms. Unless documented otherwise, results
// are NOT saturated to [-1, 1]; call clip() explicitly when needed.

/// Elementwise sum of two buffers (same sample rate / channels / frames).
StatusOr<AudioBuffer> add(const AudioBuffer& a, const AudioBuffer& b);

/// Weighted mix: weight_a * a + weight_b * b (same layout required).
StatusOr<AudioBuffer> mix_weighted(const AudioBuffer& a, float weight_a, const AudioBuffer& b,
                                   float weight_b);

/// Frame-wise concatenation (same sample rate / channels).
StatusOr<AudioBuffer> concat(const AudioBuffer& a, const AudioBuffer& b);

/// Time-reversed copy (frame order reversed, channel order preserved).
AudioBuffer reverse(const AudioBuffer& input);

/// Zero-padded copy with `head_frames` before and `tail_frames` after.
StatusOr<AudioBuffer> pad(const AudioBuffer& input, int head_frames, int tail_frames);

/// Per-sample clamp to [lo, hi].
AudioBuffer clip(const AudioBuffer& input, float lo = -1.f, float hi = 1.f);

/// Scale so the peak absolute value equals `target`. Silent input is
/// returned unchanged (any gain satisfies the goal).
StatusOr<AudioBuffer> normalize_peak(const AudioBuffer& input, float target = 1.f);

/// Scale so the global RMS over all samples equals `target_rms`.
/// Errors on digital silence (RMS == 0).
StatusOr<AudioBuffer> normalize_rms(const AudioBuffer& input, float target_rms = 0.1f);

/// Snap samples to the grid of signed PCM `bits` (8/16/24) — quantization
/// simulation in the float domain (no dither). bits == 32 returns a copy.
StatusOr<AudioBuffer> quantize(const AudioBuffer& input, int bits);

/// Split into per-channel mono buffers.
StatusOr<std::vector<AudioBuffer>> split_channels(const AudioBuffer& input);

/// Interleave mono buffers (same sample rate / frame count) into one
/// multi-channel buffer.
StatusOr<AudioBuffer> merge_channels(const std::vector<AudioBuffer>& channels);

/// Channel-count conversion. Supported: N -> 1 (mean downmix), 1 -> N
/// (channel copy), N -> N (unchanged). Other pairs are ambiguous and error.
StatusOr<AudioBuffer> convert_channels(const AudioBuffer& input, int target_channels);

/// Swap the two channels of a stereo (2-channel) buffer.
StatusOr<AudioBuffer> swap_stereo(const AudioBuffer& input);

}  // namespace oa
