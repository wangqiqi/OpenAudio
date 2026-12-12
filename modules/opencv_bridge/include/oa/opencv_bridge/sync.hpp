#pragma once

/// Audio/video alignment primitives: frame timestamps and sample offsets.
/// This header is part of the optional opencv_bridge module (WITH_OPENCV);
/// it does not itself use OpenCV types.

#include <oa/core/core.hpp>

#include <cstdint>

namespace oa {
namespace opencv_bridge {

/// The two clocks an A/V pipeline has to reconcile.
struct AvSync {
  int sample_rate = 16000;
  double fps = 30.0;
};

/// First sample belonging to `frame` (nearest sample; frame 0 is sample 0).
std::int64_t frame_to_sample(std::int64_t frame, const AvSync& sync);

/// Video frame holding `sample` (floor; sample 0 is frame 0).
std::int64_t sample_to_frame(std::int64_t sample, const AvSync& sync);

/// Presentation timestamp of `frame` in microseconds (nearest).
std::int64_t frame_to_microseconds(std::int64_t frame, double fps);

/// Audio covering `frame_count` video frames starting at `first_frame`,
/// clamped to the buffer. An empty span yields an empty buffer.
AudioBuffer audio_slice_for_frames(const AudioBuffer& audio, std::int64_t first_frame,
                                   std::int64_t frame_count, double fps);

}  // namespace opencv_bridge
}  // namespace oa
