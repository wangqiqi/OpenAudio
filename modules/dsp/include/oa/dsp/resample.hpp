#pragma once

#include <oa/core/core.hpp>

namespace oa {
namespace dsp {

/// Linear-interpolation resampler (v0.1). Replace with r8brain later if needed.
StatusOr<AudioBuffer> resample(const AudioBuffer& input, int target_sample_rate);

}  // namespace dsp
}  // namespace oa
