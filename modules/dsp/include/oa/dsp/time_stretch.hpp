#pragma once

#include <oa/core/core.hpp>

namespace oa {
namespace dsp {

// Time-scale modification: change the duration without moving the pitch
// (WSOLA — waveform-similarity overlap-add). In-tree, time domain; see
// research/decisions/time-stretch.md for why not a phase vocoder.

struct TimeStretchOptions {
  int frame_length = 0;  // window in frames; 0 => 32 ms rounded to a power of two
  int hop_length = 0;    // synthesis hop; 0 => frame_length / 2
  int tolerance = 0;     // search range (+-frames) around the natural continuation;
                         // 0 => frame_length / 2
};

/// Stretch `input` by `rate` (duration scales by 1/rate): rate 2 halves the
/// length, 0.5 doubles it. Pitch, timbre and the sample rate are unchanged;
/// rate == 1 returns the input as is. rate must lie in [1/8, 8].
///
/// Transients are protected: on slow-down an energy-onset lock keeps attacks
/// at their natural position and the analysis position never rewinds; on
/// speed-up each window slides so attacks sit mid-window instead of being
/// diluted at an overlap-add edge. Clean to 0.25x~3x on clicks, dual
/// partials and real music.
///
/// All channels share the segment positions, so inter-channel timing is
/// kept. The output has max(1, lround(num_frames / rate)) frames. Audio in
/// the first and last frame fades through the zero padding beyond the
/// input. Deterministic.
StatusOr<AudioBuffer> time_stretch(const AudioBuffer& input, double rate,
                                   const TimeStretchOptions& opt = {});

/// Shift the pitch by `semitones` and keep the duration: time_stretch() by
/// the matching ratio, then an anti-aliased resample back to the original
/// length. Formants move with the pitch (no envelope preservation).
StatusOr<AudioBuffer> pitch_shift(const AudioBuffer& input, double semitones,
                                  const TimeStretchOptions& opt = {});

}  // namespace dsp
}  // namespace oa
