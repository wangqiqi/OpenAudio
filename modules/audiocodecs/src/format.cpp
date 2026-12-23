// Format dispatch for audiocodecs: extension-first routing with a
// magic-byte sniffing fallback, plus the error contract shared by all
// entry points (NotImplemented for known-but-unbuilt codecs, InvalidArg
// for unrecognized input, IoError for parse failures).

#include "codecs_internal.hpp"

#include <oa/audiocodecs/io.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>

namespace oa {
namespace audiocodecs {
namespace {

std::string extension_of(const std::string& path) {
  const auto pos = path.find_last_of('.');
  if (pos == std::string::npos) {
    return {};
  }
  std::string ext = path.substr(pos);
  for (auto& c : ext) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return ext;
}

const char* format_name(FileFormat fmt) {
  switch (fmt) {
    case FileFormat::kWav:
      return "WAV";
    case FileFormat::kAiff:
      return "AIFF";
    case FileFormat::kMp3:
      return "MP3";
    case FileFormat::kOggVorbis:
      return "OGG Vorbis";
    case FileFormat::kFlac:
      return "FLAC";
    case FileFormat::kOpus:
      return "Opus";
    case FileFormat::kUnknown:
      break;
  }
  return "unknown";
}

StatusOr<AudioBuffer> dispatch_read(FileFormat fmt, const std::string& filename) {
  switch (fmt) {
    case FileFormat::kWav:
      return read_wav_streaming(filename);
    case FileFormat::kAiff:
      return read_aiff_file(filename);
    case FileFormat::kMp3:
      return read_mp3_file(filename);
    case FileFormat::kOggVorbis:
      return read_ogg_file(filename);
    case FileFormat::kFlac:
#ifdef OA_HAVE_FLAC
      return read_flac_file(filename);
#else
      return Status::error(StatusCode::NotImplemented,
                           std::string("read: ") + format_name(fmt) +
                               " decoding is not implemented in this build (rebuild with WITH_FLAC)");
#endif
    case FileFormat::kOpus:
#ifdef OA_HAVE_OPUS
      return read_opus_file(filename);
#else
      return Status::error(StatusCode::NotImplemented,
                           std::string("read: ") + format_name(fmt) +
                               " decoding is not implemented in this build (rebuild with WITH_OPUS)");
#endif
    case FileFormat::kUnknown:
      break;
  }
  return Status::error(StatusCode::InvalidArg, "read: unrecognized audio format");
}

StatusOr<AudioBuffer> dispatch_decode_memory(FileFormat fmt, const std::uint8_t* data,
                                             std::size_t size) {
  switch (fmt) {
    case FileFormat::kWav:
      return decode_wav_bytes(data, size);
    case FileFormat::kAiff:
      return decode_aiff_bytes(data, size);
    case FileFormat::kMp3:
      return decode_mp3_bytes(data, size);
    case FileFormat::kOggVorbis:
      return decode_ogg_bytes(data, size);
    case FileFormat::kFlac:
#ifdef OA_HAVE_FLAC
      return decode_flac_bytes(data, size);
#else
      return Status::error(StatusCode::NotImplemented,
                           std::string("decodeMemory: ") + format_name(fmt) +
                               " decoding is not implemented in this build (rebuild with WITH_FLAC)");
#endif
    case FileFormat::kOpus:
#ifdef OA_HAVE_OPUS
      return decode_opus_bytes(data, size);
#else
      return Status::error(StatusCode::NotImplemented,
                           std::string("decodeMemory: ") + format_name(fmt) +
                               " decoding is not implemented in this build (rebuild with WITH_OPUS)");
#endif
    case FileFormat::kUnknown:
      break;
  }
  return Status::error(StatusCode::InvalidArg, "decodeMemory: unrecognized audio format");
}

}  // namespace

FileFormat format_from_extension(const std::string& path) {
  const std::string ext = extension_of(path);
  if (ext == ".wav") {
    return FileFormat::kWav;
  }
  if (ext == ".aiff" || ext == ".aif") {
    return FileFormat::kAiff;
  }
  if (ext == ".mp3") {
    return FileFormat::kMp3;
  }
  if (ext == ".ogg" || ext == ".oga") {
    return FileFormat::kOggVorbis;
  }
  if (ext == ".flac") {
    return FileFormat::kFlac;
  }
  if (ext == ".opus") {
    return FileFormat::kOpus;
  }
  return FileFormat::kUnknown;
}

FileFormat sniff_format(const std::uint8_t* data, std::size_t size) {
  if (data == nullptr || size < 4) {
    return FileFormat::kUnknown;
  }
  if (std::memcmp(data, "RIFF", 4) == 0 && size >= 12 && std::memcmp(data + 8, "WAVE", 4) == 0) {
    return FileFormat::kWav;
  }
  // AIFF / AIFF-C: "FORM" + size + form type ("AIFF" uncompressed, "AIFC"
  // compressed). A short buffer with the FORM magic alone is not enough — the
  // form type decides, so it falls through to kUnknown.
  if (std::memcmp(data, "FORM", 4) == 0 && size >= 12 &&
      (std::memcmp(data + 8, "AIFF", 4) == 0 || std::memcmp(data + 8, "AIFC", 4) == 0)) {
    return FileFormat::kAiff;
  }
  if (std::memcmp(data, "OggS", 4) == 0) {
    // Opus rides in an Ogg container too: tell them apart by the first
    // packet header ("OpusHead" starts at offset 28 in the ID page).
    const std::size_t window = std::min<std::size_t>(size, 100);
    for (std::size_t i = 4; i + 8 <= window; ++i) {
      if (std::memcmp(data + i, "OpusHead", 8) == 0) {
        return FileFormat::kOpus;
      }
    }
    return FileFormat::kOggVorbis;
  }
  if (std::memcmp(data, "fLaC", 4) == 0) {
    return FileFormat::kFlac;
  }
  if (size >= 3 && std::memcmp(data, "ID3", 3) == 0) {
    return FileFormat::kMp3;
  }
  // Bare MPEG audio frame sync (no ID3 tag in front).
  if (data[0] == 0xFFu && (data[1] & 0xE0u) == 0xE0u) {
    return FileFormat::kMp3;
  }
  return FileFormat::kUnknown;
}

StatusOr<AudioBuffer> decodeMemory(const std::uint8_t* data, std::size_t size,
                                   const std::string& hint_ext) {
  if (data == nullptr || size == 0) {
    return Status::error(StatusCode::InvalidArg, "decodeMemory: empty input");
  }
  FileFormat fmt = sniff_format(data, size);
  if (fmt == FileFormat::kUnknown) {
    fmt = format_from_extension(hint_ext);
  }
  return dispatch_decode_memory(fmt, data, size);
}

StatusOr<AudioBuffer> read(const std::string& filename) {
  const FileFormat fmt = format_from_extension(filename);
  if (fmt != FileFormat::kUnknown) {
    return dispatch_read(fmt, filename);
  }
  // Unknown extension: sniff the leading bytes instead of trusting the name.
  std::ifstream ifs(filename, std::ios::binary);
  if (!ifs) {
    return Status::error(StatusCode::IoError, "read: cannot open " + filename);
  }
  std::uint8_t head[64];
  ifs.read(reinterpret_cast<char*>(head), sizeof(head));
  const std::size_t n = static_cast<std::size_t>(ifs.gcount());
  if (n == 0) {
    return Status::error(StatusCode::IoError, "read: empty file");
  }
  const FileFormat sniffed = sniff_format(head, n);
  if (sniffed == FileFormat::kUnknown) {
    return Status::error(StatusCode::InvalidArg,
                         "read: unrecognized audio format (ext=" + extension_of(filename) + ")");
  }
  return dispatch_read(sniffed, filename);
}

Status write(const std::string& filename, const AudioBuffer& buffer, const EncodeParams& params) {
  switch (format_from_extension(filename)) {
    case FileFormat::kWav:
      return write_wav_file(filename, buffer, params.bits_per_sample);
    case FileFormat::kFlac:
#ifdef OA_HAVE_FLAC
      return write_flac_file(filename, buffer, params.bits_per_sample);
#else
      return Status::error(StatusCode::NotImplemented,
                           "write: FLAC encoding is not implemented in this build "
                           "(rebuild with WITH_FLAC)");
#endif
    case FileFormat::kAiff:
    case FileFormat::kMp3:
    case FileFormat::kOggVorbis:
      return Status::error(StatusCode::NotImplemented,
                           std::string("write: ") + format_name(format_from_extension(filename)) +
                               " encoding is not implemented in this build");
    case FileFormat::kOpus:
#ifdef OA_HAVE_OPUS
      return write_opus_file(filename, buffer, params.opus_bitrate_kbps);
#else
      return Status::error(StatusCode::NotImplemented,
                           "write: Opus encoding is not implemented in this build "
                           "(rebuild with WITH_OPUS)");
#endif
    case FileFormat::kUnknown:
      break;
  }
  return Status::error(StatusCode::InvalidArg, "write: unrecognized audio file extension");
}

}  // namespace audiocodecs
}  // namespace oa
