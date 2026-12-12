#pragma once

#include <oa/core/core.hpp>

#include <string>

namespace oa {
namespace audiocodecs {

struct EncodeParams {
  /// For WAV: 16, 24 (PCM) or 32 (float). Default 16-bit PCM.
  int bits_per_sample = 16;
};

/// Read audio file into float32 interleaved AudioBuffer.
/// v0.1: WAV (PCM16 / float32). MP3/FLAC via miniaudio when vendored.
StatusOr<AudioBuffer> read(const std::string& filename);

StatusOr<AudioBuffer> decodeMemory(const std::uint8_t* data, std::size_t size,
                                   const std::string& hint_ext = ".wav");

/** Write `buffer` to a WAV file; EncodeParams picks 16/24-bit PCM or
 * 32-bit float (16-bit PCM by default). Overwrites an existing file. */
Status write(const std::string& filename, const AudioBuffer& buffer,
             const EncodeParams& params = {});

}  // namespace audiocodecs
}  // namespace oa
