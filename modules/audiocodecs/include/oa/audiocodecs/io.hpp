#pragma once

#include <oa/core/core.hpp>

#include <cstddef>
#include <cstdint>
#include <string>

namespace oa {
namespace audiocodecs {

struct EncodeParams {
  /// For WAV: 16, 24 (PCM) or 32 (float). Default 16-bit PCM.
  /// For FLAC: 16 or 24 (symmetric lossless scaling). Unused by Opus.
  int bits_per_sample = 16;
  /// For Opus encode: target bitrate in kbps (6..512, default 96).
  int opus_bitrate_kbps = 96;
};

/// Container/codec recognized by the dispatch layer. Dispatch is
/// extension-first with a magic-byte sniffing fallback.
enum class FileFormat {
  kWav,
  kAiff,
  kMp3,
  kOggVorbis,
  kFlac,
  kOpus,
  kUnknown,
};

/// Map a filename (or a bare ".ext") to its format, case-insensitively.
/// Returns kUnknown for unrecognized extensions.
FileFormat format_from_extension(const std::string& path);

/// Identify the format from leading magic bytes (RIFF/WAVE, FORM with an
/// AIFF/AIFC form type, OggS with an OpusHead or Vorbis first packet, fLaC,
/// ID3 or a bare MPEG frame sync). Returns kUnknown for empty or foreign data.
FileFormat sniff_format(const std::uint8_t* data, std::size_t size);

/// Read audio file into float32 interleaved AudioBuffer.
/// Supported: WAV, AIFF, MP3, OGG Vorbis; FLAC (`WITH_FLAC`) and Opus
/// (`WITH_OPUS`) when their options are enabled (otherwise
/// StatusCode::NotImplemented). AIFF-C files whose compressionType is not
/// NONE/twos/sowt also report StatusCode::NotImplemented, naming the code.
/// Unrecognized input returns StatusCode::InvalidArg, parse failures IoError.
StatusOr<AudioBuffer> read(const std::string& filename);

/// Decode audio bytes. The container is sniffed from magic bytes first and
/// falls back to `hint_ext`; same error contract as read().
StatusOr<AudioBuffer> decodeMemory(const std::uint8_t* data, std::size_t size,
                                   const std::string& hint_ext = ".wav");

/** Write `buffer`; the codec follows the filename extension. EncodeParams
 * picks 16/24-bit PCM or 32-bit float (WAV only for now). Overwrites an
 * existing file. */
Status write(const std::string& filename, const AudioBuffer& buffer,
             const EncodeParams& params = {});

}  // namespace audiocodecs
}  // namespace oa
