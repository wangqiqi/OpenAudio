#include <oa/opencv_bridge/sync.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace oa {
namespace opencv_bridge {

std::int64_t frame_to_sample(std::int64_t frame, const AvSync& sync) {
  if (sync.fps <= 0.0 || sync.sample_rate <= 0) {
    return 0;
  }
  return static_cast<std::int64_t>(std::llround(static_cast<double>(frame) *
                                                static_cast<double>(sync.sample_rate) / sync.fps));
}

std::int64_t sample_to_frame(std::int64_t sample, const AvSync& sync) {
  if (sync.fps <= 0.0 || sync.sample_rate <= 0) {
    return 0;
  }
  return static_cast<std::int64_t>(std::floor(static_cast<double>(sample) * sync.fps /
                                              static_cast<double>(sync.sample_rate)));
}

std::int64_t frame_to_microseconds(std::int64_t frame, double fps) {
  if (fps <= 0.0) {
    return 0;
  }
  return static_cast<std::int64_t>(std::llround(static_cast<double>(frame) * 1.0e6 / fps));
}

AudioBuffer audio_slice_for_frames(const AudioBuffer& audio, std::int64_t first_frame,
                                   std::int64_t frame_count, double fps) {
  const std::int64_t total = audio.num_frames();
  const AvSync sync{audio.sample_rate(), fps};
  const std::int64_t start =
      std::clamp<std::int64_t>(frame_to_sample(first_frame, sync), 0, total);
  const std::int64_t end =
      std::clamp<std::int64_t>(frame_to_sample(first_frame + frame_count, sync), 0, total);
  if (end <= start) {
    return AudioBuffer(0, audio.format());
  }
  AudioBuffer out(static_cast<int>(end - start), audio.format());
  const int ch = audio.num_channels();
  const std::size_t offset = static_cast<std::size_t>(start) * static_cast<std::size_t>(ch);
  const std::size_t count = static_cast<std::size_t>(end - start) * static_cast<std::size_t>(ch);
  std::copy(audio.data() + offset, audio.data() + offset + count, out.data());
  return out;
}

}  // namespace opencv_bridge
}  // namespace oa
