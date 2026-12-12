#pragma once

#include <oa/core/core.hpp>

namespace oa {
namespace dsp {

/// Polyphase windowed-sinc resampler with anti-aliasing (in-tree). Handles
/// both up- and downsampling; output length = round(n * target/source).
/// Samples within ~taps of either end fade through the zero-padded edge.
StatusOr<AudioBuffer> resample(const AudioBuffer& input, int target_sample_rate);

}  // namespace dsp
}  // namespace oa
