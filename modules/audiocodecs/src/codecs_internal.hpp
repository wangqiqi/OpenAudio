#pragma once

// Internal wiring shared by the audiocodecs source files. Not installed —
// the public API lives in <oa/audiocodecs/io.hpp>.

#include <oa/audiocodecs/io.hpp>

#include <cstddef>
#include <cstdint>
#include <string>

namespace oa {
namespace audiocodecs {

// Full-buffer WAV decode (RIFF/WAVE, PCM 8/16/24/32-bit + float32).
StatusOr<AudioBuffer> decode_wav_bytes(const std::uint8_t* data, std::size_t size);

// Streaming WAV file reader (constant memory for large files).
StatusOr<AudioBuffer> read_wav_streaming(const std::string& filename);

// WAV writer (16/24-bit PCM or 32-bit float).
Status write_wav_file(const std::string& path, const AudioBuffer& buffer, int bits);

}  // namespace audiocodecs
}  // namespace oa
