#pragma once

// Internal wiring shared by the audiocodecs source files. Not installed —
// the public API lives in <oa/audiocodecs/io.hpp>.

#include <oa/audiocodecs/io.hpp>

#include <cstddef>
#include <cstdint>
#include <string>

namespace oa {
namespace audiocodecs {

// Decode-time PCM allocation cap (SPRINT-010: OOM DoS hardening). A crafted
// stream can claim a huge frame count (MP3 Xing/Info tag) or accumulate PCM
// without bound inside a decode callback (FLAC/Opus/OGG write loops), so
// every decode path checks the prospective frames*channels*sizeof(float)
// against this cap before allocating. 1 GiB keeps the worst case under the
// CI fuzz rss_limit_mb=2048 with ASan shadow headroom; the value and its
// re-review rules are frozen in .growing/plan.md SPRINT-010.
constexpr std::uint64_t kMaxDecodedPcmBytes = 1ull << 30;  // 1073741824

/// True when decoding `frames` interleaved float32 frames across `channels`
/// channels stays within kMaxDecodedPcmBytes. Overflow-safe by construction:
/// compares via division, never forms frames*channels*4 (hostile counts like
/// 2^62 would overflow). Callers validate the stream format first
/// (channels > 0); the guard here is defensive.
inline bool decoded_pcm_within_cap(std::uint64_t frames, int channels) {
  if (channels <= 0) {
    return false;
  }
  const std::uint64_t bytes_per_frame = static_cast<std::uint64_t>(channels) * 4ull;
  return frames <= kMaxDecodedPcmBytes / bytes_per_frame;
}

/// The canonical over-cap rejection fragment (callers prefix their ctx and
/// format name): names the cap bound so tests and users can pin it exactly.
inline std::string decoded_pcm_cap_message() {
  return "decoded pcm exceeds " + std::to_string(kMaxDecodedPcmBytes) + "-byte cap";
}

// Full-buffer WAV decode (RIFF/WAVE, PCM 8/16/24/32-bit + float32).
StatusOr<AudioBuffer> decode_wav_bytes(const std::uint8_t* data, std::size_t size);

// Streaming WAV file reader (constant memory for large files).
StatusOr<AudioBuffer> read_wav_streaming(const std::string& filename);

// AIFF / AIFF-C reader (FORM/AIFF|AIFC, COMM, SSND; big-endian PCM
// 8/16/24/32-bit). Full-buffer decode; AIFF-C compressionType other than
// NONE/twos/sowt reports NotImplemented.
StatusOr<AudioBuffer> decode_aiff_bytes(const std::uint8_t* data, std::size_t size);
StatusOr<AudioBuffer> read_aiff_file(const std::string& filename);

// WAV writer (16/24-bit PCM or 32-bit float).
Status write_wav_file(const std::string& path, const AudioBuffer& buffer, int bits);

// Full-buffer MP3 decode (MPEG-1/2/2.5 Layer III, via vendored dr_mp3).
StatusOr<AudioBuffer> decode_mp3_bytes(const std::uint8_t* data, std::size_t size);

// Streaming MP3 file reader (dr_mp3 reads from disk; output is float32).
StatusOr<AudioBuffer> read_mp3_file(const std::string& filename);

// Full-buffer Ogg Vorbis decode (via vendored stb_vorbis).
StatusOr<AudioBuffer> decode_ogg_bytes(const std::uint8_t* data, std::size_t size);

// Ogg Vorbis file reader (stb_vorbis reads from disk; output is float32).
StatusOr<AudioBuffer> read_ogg_file(const std::string& filename);

// FLAC decode (libFLAC); compiled only when WITH_FLAC is ON. Without it the
// dispatch layer reports NotImplemented for .flac.
StatusOr<AudioBuffer> decode_flac_bytes(const std::uint8_t* data, std::size_t size);
StatusOr<AudioBuffer> read_flac_file(const std::string& filename);

// FLAC encode (16/24-bit); compiled only when WITH_FLAC is ON.
Status write_flac_file(const std::string& path, const AudioBuffer& buffer, int bits);

// Opus decode (libopus + in-tree minimal Ogg demux); compiled only when
// WITH_OPUS is ON. Without it the dispatch layer reports NotImplemented.
StatusOr<AudioBuffer> decode_opus_bytes(const std::uint8_t* data, std::size_t size);
StatusOr<AudioBuffer> read_opus_file(const std::string& filename);

// Opus encode (libopus + in-tree Ogg mux); compiled only when WITH_OPUS is
// ON. Input is linearly resampled to the 48 kHz Opus native rate.
Status write_opus_file(const std::string& path, const AudioBuffer& buffer, int bitrate_kbps);

}  // namespace audiocodecs
}  // namespace oa
