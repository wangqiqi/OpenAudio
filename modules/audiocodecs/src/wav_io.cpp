#include <oa/audiocodecs/io.hpp>

#include "decode_internal.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <vector>

namespace oa {
namespace audiocodecs {
namespace {

#pragma pack(push, 1)
struct RiffHeader {
  char riff[4];
  std::uint32_t size;
  char wave[4];
};

struct ChunkHeader {
  char id[4];
  std::uint32_t size;
};

struct FmtChunk {
  std::uint16_t audio_format;
  std::uint16_t num_channels;
  std::uint32_t sample_rate;
  std::uint32_t byte_rate;
  std::uint16_t block_align;
  std::uint16_t bits_per_sample;
};
#pragma pack(pop)

bool id_eq(const char* a, const char* b) { return std::memcmp(a, b, 4) == 0; }

StatusOr<AudioBuffer> decode_wav_bytes(const std::uint8_t* data, std::size_t size) {
  if (size < sizeof(RiffHeader) + sizeof(ChunkHeader) + sizeof(FmtChunk)) {
    return Status::error(StatusCode::IoError, "wav: too small");
  }

  const auto* riff = reinterpret_cast<const RiffHeader*>(data);
  if (!id_eq(riff->riff, "RIFF") || !id_eq(riff->wave, "WAVE")) {
    return Status::error(StatusCode::IoError, "wav: not RIFF/WAVE");
  }

  std::size_t off = sizeof(RiffHeader);
  FmtChunk fmt{};
  bool have_fmt = false;
  const std::uint8_t* pcm = nullptr;
  std::uint32_t pcm_size = 0;

  while (off + sizeof(ChunkHeader) <= size) {
    ChunkHeader ch{};
    std::memcpy(&ch, data + off, sizeof(ch));
    off += sizeof(ChunkHeader);
    if (off + ch.size > size) {
      return Status::error(StatusCode::IoError, "wav: truncated chunk");
    }
    if (id_eq(ch.id, "fmt ")) {
      if (ch.size < 16) {
        return Status::error(StatusCode::IoError, "wav: bad fmt");
      }
      std::memcpy(&fmt, data + off, sizeof(FmtChunk));
      have_fmt = true;
    } else if (id_eq(ch.id, "data")) {
      pcm = data + off;
      pcm_size = ch.size;
    }
    off += ch.size + (ch.size & 1u);
  }

  if (!have_fmt || pcm == nullptr) {
    return Status::error(StatusCode::IoError, "wav: missing fmt/data");
  }
  if (fmt.num_channels == 0 || fmt.sample_rate == 0) {
    return Status::error(StatusCode::IoError, "wav: bad format fields");
  }

  AudioFormat af;
  af.sample_rate = static_cast<int>(fmt.sample_rate);
  af.num_channels = static_cast<int>(fmt.num_channels);

  const int bps = fmt.bits_per_sample;
  if (bps != 8 && bps != 16 && bps != 32) {
    return Status::error(StatusCode::IoError, "wav: unsupported bit depth");
  }
  const int frame_bytes = af.num_channels * (bps / 8);
  if (frame_bytes <= 0 || pcm_size % static_cast<std::uint32_t>(frame_bytes) != 0) {
    return Status::error(StatusCode::IoError, "wav: bad data size");
  }
  const int n_frames = static_cast<int>(pcm_size / static_cast<std::uint32_t>(frame_bytes));
  AudioBuffer buf(n_frames, af);
  float* out = buf.data();

  if (fmt.audio_format == 1 && bps == 16) {
    const auto* s = reinterpret_cast<const std::int16_t*>(pcm);
    const std::size_t n = buf.num_samples();
    for (std::size_t i = 0; i < n; ++i) {
      out[i] = static_cast<float>(s[i]) / 32768.f;
    }
  } else if (fmt.audio_format == 3 && bps == 32) {
    std::memcpy(out, pcm, pcm_size);
  } else if (fmt.audio_format == 1 && bps == 32) {
    const auto* s = reinterpret_cast<const std::int32_t*>(pcm);
    const std::size_t n = buf.num_samples();
    for (std::size_t i = 0; i < n; ++i) {
      out[i] = static_cast<float>(s[i]) / 2147483648.f;
    }
  } else if (fmt.audio_format == 1 && bps == 8) {
    const std::size_t n = buf.num_samples();
    for (std::size_t i = 0; i < n; ++i) {
      out[i] = (static_cast<float>(pcm[i]) - 128.f) / 128.f;
    }
  } else {
    return Status::error(StatusCode::IoError, "wav: unsupported format");
  }
  return buf;
}

Status write_wav_file(const std::string& path, const AudioBuffer& buffer, int bits) {
  if (buffer.empty()) {
    return Status::error(StatusCode::InvalidArg, "write: empty buffer");
  }
  if (bits != 16 && bits != 32) {
    return Status::error(StatusCode::InvalidArg, "write: bits must be 16 or 32");
  }

  const int ch = buffer.num_channels();
  const int frames = buffer.num_frames();
  const int bytes_per_sample = bits / 8;
  const std::uint32_t data_size =
      static_cast<std::uint32_t>(frames) * static_cast<std::uint32_t>(ch * bytes_per_sample);

  std::vector<std::uint8_t> pcm(data_size);
  if (bits == 16) {
    auto* s = reinterpret_cast<std::int16_t*>(pcm.data());
    for (std::size_t i = 0; i < buffer.num_samples(); ++i) {
      float v = std::max(-1.f, std::min(1.f, buffer.data()[i]));
      s[i] = static_cast<std::int16_t>(std::lrintf(v * 32767.f));
    }
  } else {
    std::memcpy(pcm.data(), buffer.data(), data_size);
  }

  RiffHeader riff{};
  std::memcpy(riff.riff, "RIFF", 4);
  std::memcpy(riff.wave, "WAVE", 4);
  riff.size = 4 + (8 + 16) + (8 + data_size);

  ChunkHeader fmt_hdr{};
  std::memcpy(fmt_hdr.id, "fmt ", 4);
  fmt_hdr.size = 16;

  FmtChunk fmt{};
  fmt.audio_format = (bits == 32) ? 3 : 1;
  fmt.num_channels = static_cast<std::uint16_t>(ch);
  fmt.sample_rate = static_cast<std::uint32_t>(buffer.sample_rate());
  fmt.bits_per_sample = static_cast<std::uint16_t>(bits);
  fmt.block_align = static_cast<std::uint16_t>(ch * bytes_per_sample);
  fmt.byte_rate = fmt.sample_rate * fmt.block_align;

  ChunkHeader data_hdr{};
  std::memcpy(data_hdr.id, "data", 4);
  data_hdr.size = data_size;

  std::ofstream ofs(path, std::ios::binary);
  if (!ofs) {
    return Status::error(StatusCode::IoError, "write: cannot open file");
  }
  ofs.write(reinterpret_cast<const char*>(&riff), sizeof(riff));
  ofs.write(reinterpret_cast<const char*>(&fmt_hdr), sizeof(fmt_hdr));
  ofs.write(reinterpret_cast<const char*>(&fmt), sizeof(fmt));
  ofs.write(reinterpret_cast<const char*>(&data_hdr), sizeof(data_hdr));
  ofs.write(reinterpret_cast<const char*>(pcm.data()), static_cast<std::streamsize>(pcm.size()));
  if (!ofs) {
    return Status::error(StatusCode::IoError, "write: failed");
  }
  return Status::OK();
}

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

}  // namespace

StatusOr<AudioBuffer> decodeMemory(const std::uint8_t* data, std::size_t size,
                                   const std::string& hint_ext) {
  std::string ext = hint_ext;
  for (auto& c : ext) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  if (ext == ".wav" || ext.empty()) {
    auto wav = decode_wav_bytes(data, size);
    if (wav.ok()) {
      return wav;
    }
    // Fall through to miniaudio for odd WAV variants when available.
  }
#if defined(OA_WITH_MINIAUDIO)
  return decode_with_miniaudio(data, size);
#else
  if (ext == ".wav" || ext.empty()) {
    return decode_wav_bytes(data, size);
  }
  return Status::error(StatusCode::NotImplemented,
                       "decodeMemory: format requires WITH_MINIAUDIO");
#endif
}

StatusOr<AudioBuffer> read(const std::string& filename) {
  std::ifstream ifs(filename, std::ios::binary);
  if (!ifs) {
    return Status::error(StatusCode::IoError, "read: cannot open " + filename);
  }
  ifs.seekg(0, std::ios::end);
  const auto len = ifs.tellg();
  if (len <= 0) {
    return Status::error(StatusCode::IoError, "read: empty file");
  }
  ifs.seekg(0, std::ios::beg);
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(len));
  ifs.read(reinterpret_cast<char*>(bytes.data()), len);
  return decodeMemory(bytes.data(), bytes.size(), extension_of(filename));
}

Status write(const std::string& filename, const AudioBuffer& buffer, const EncodeParams& params) {
  const auto ext = extension_of(filename);
  if (ext == ".wav" || ext.empty()) {
    return write_wav_file(filename, buffer, params.bits_per_sample);
  }
  return Status::error(StatusCode::NotImplemented, "write: only WAV supported in v0.1");
}

}  // namespace audiocodecs
}  // namespace oa
