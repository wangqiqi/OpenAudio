#include "decode_internal.hpp"

#if defined(OA_WITH_MINIAUDIO)

#include "miniaudio/miniaudio.h"

#include <algorithm>
#include <vector>

namespace oa {
namespace audiocodecs {

StatusOr<AudioBuffer> decode_with_miniaudio(const std::uint8_t* data, std::size_t size) {
  ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, 0, 0);
  ma_decoder decoder;
  if (ma_decoder_init_memory(data, size, &cfg, &decoder) != MA_SUCCESS) {
    return Status::error(StatusCode::IoError, "miniaudio: decode init failed");
  }

  ma_uint64 frame_count = 0;
  if (ma_decoder_get_length_in_pcm_frames(&decoder, &frame_count) != MA_SUCCESS || frame_count == 0) {
    // Unknown length — read until EOF into a growable buffer
    std::vector<float> samples;
    std::vector<float> chunk(4096 * decoder.outputChannels);
    for (;;) {
      ma_uint64 got = 0;
      ma_result r = ma_decoder_read_pcm_frames(&decoder, chunk.data(), 4096, &got);
      if (got > 0) {
        samples.insert(samples.end(), chunk.begin(),
                       chunk.begin() + static_cast<std::ptrdiff_t>(got * decoder.outputChannels));
      }
      if (r != MA_SUCCESS || got == 0) {
        break;
      }
    }
    AudioFormat fmt;
    fmt.sample_rate = static_cast<int>(decoder.outputSampleRate);
    fmt.num_channels = static_cast<int>(decoder.outputChannels);
    const int frames = fmt.num_channels > 0
                           ? static_cast<int>(samples.size() / static_cast<std::size_t>(fmt.num_channels))
                           : 0;
    ma_decoder_uninit(&decoder);
    if (frames <= 0) {
      return Status::error(StatusCode::IoError, "miniaudio: empty decode");
    }
    AudioBuffer buf(frames, fmt);
    std::copy(samples.begin(), samples.begin() + buf.num_samples(), buf.data());
    return buf;
  }

  AudioFormat fmt;
  fmt.sample_rate = static_cast<int>(decoder.outputSampleRate);
  fmt.num_channels = static_cast<int>(decoder.outputChannels);
  AudioBuffer buf(static_cast<int>(frame_count), fmt);
  ma_uint64 got = 0;
  if (ma_decoder_read_pcm_frames(&decoder, buf.data(), frame_count, &got) != MA_SUCCESS || got == 0) {
    ma_decoder_uninit(&decoder);
    return Status::error(StatusCode::IoError, "miniaudio: read frames failed");
  }
  ma_decoder_uninit(&decoder);
  if (got != frame_count) {
    return buf.view(0, static_cast<int>(got));
  }
  return buf;
}

}  // namespace audiocodecs
}  // namespace oa

#else

namespace oa {
namespace audiocodecs {

StatusOr<AudioBuffer> decode_with_miniaudio(const std::uint8_t*, std::size_t) {
  return Status::error(StatusCode::NotImplemented, "built without miniaudio");
}

}  // namespace audiocodecs
}  // namespace oa

#endif
