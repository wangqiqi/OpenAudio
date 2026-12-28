// MP3 decode via the vendored dr_mp3 single-file library (public domain /
// MIT-0, 3rdparty/dr_libs/dr_mp3.h). Implementation unit only: dr_mp3 is
// compiled here and never leaks into public headers (AGENTS.md hard rule 3).

#define DR_MP3_IMPLEMENTATION
#include "dr_libs/dr_mp3.h"

#include "codecs_internal.hpp"

#include <cstdint>
#include <limits>
#include <string>

namespace oa {
namespace audiocodecs {
namespace {

// Shared tail: drain an initialized drmp3 stream into an AudioBuffer.
// `ctx` prefixes error messages ("decodeMemory: " / "read: ").
StatusOr<AudioBuffer> drain_drmp3(drmp3* mp3, const char* ctx) {
  const int sample_rate = static_cast<int>(mp3->sampleRate);
  const int channels = static_cast<int>(mp3->channels);
  if (sample_rate <= 0 || channels <= 0) {
    drmp3_uninit(mp3);
    return Status::error(StatusCode::IoError, std::string(ctx) + "mp3: bad stream format");
  }
  const drmp3_uint64 total = drmp3_get_pcm_frame_count(mp3);
  if (total == 0) {
    drmp3_uninit(mp3);
    return Status::error(StatusCode::IoError, std::string(ctx) + "mp3: no audio frames");
  }
  if (total > static_cast<drmp3_uint64>(std::numeric_limits<int>::max())) {
    // Same int-frame ceiling as the WAV path: AudioBuffer is int-framed and
    // StatusOr/C ABI must never see a wrapped negative (review-2026-12 FB-6).
    drmp3_uninit(mp3);
    return Status::error(StatusCode::IoError, std::string(ctx) + "mp3: stream too large");
  }
  if (!decoded_pcm_within_cap(total, channels)) {
    // SPRINT-010: the claimed frame count is stream-controlled (Xing/Info
    // tag) — the INT_MAX pin above still admits total*channels*4 bytes far
    // past physical memory (a 2390-byte crafted input measured 4.43 GB RSS).
    drmp3_uninit(mp3);
    return Status::error(StatusCode::OutOfMemory,
                         std::string(ctx) + "mp3: " + decoded_pcm_cap_message());
  }
  AudioFormat af;
  af.sample_rate = sample_rate;
  af.num_channels = channels;
  AudioBuffer buf(static_cast<int>(total), af);
  const drmp3_uint64 got = drmp3_read_pcm_frames_f32(mp3, total, buf.data());
  drmp3_uninit(mp3);
  if (got != total) {
    return Status::error(StatusCode::IoError, std::string(ctx) + "mp3: truncated stream");
  }
  return buf;
}

}  // namespace

StatusOr<AudioBuffer> decode_mp3_bytes(const std::uint8_t* data, std::size_t size) {
  drmp3 mp3;
  if (!drmp3_init_memory(&mp3, data, size, nullptr)) {
    return Status::error(StatusCode::IoError, "decodeMemory: mp3: no valid frames found");
  }
  return drain_drmp3(&mp3, "decodeMemory: ");
}

StatusOr<AudioBuffer> read_mp3_file(const std::string& filename) {
  drmp3 mp3;
  if (!drmp3_init_file(&mp3, filename.c_str(), nullptr)) {
    return Status::error(StatusCode::IoError, "read: cannot open or invalid mp3: " + filename);
  }
  return drain_drmp3(&mp3, "read: ");
}

}  // namespace audiocodecs
}  // namespace oa
