#include <oa/audiocodecs/io.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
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

// Parsed "fmt " payload with the effective wave format code resolved
// (WAVE_FORMAT_EXTENSIBLE is collapsed to its SubFormat code).
struct WavFormatInfo {
  FmtChunk fmt{};
  std::uint16_t code = 1;
};

Status parse_fmt(const std::uint8_t* payload, std::uint32_t size, WavFormatInfo& out) {
  if (size < 16) {
    return Status::error(StatusCode::IoError, "wav: bad fmt");
  }
  std::memcpy(&out.fmt, payload, sizeof(FmtChunk));
  out.code = out.fmt.audio_format;
  if (out.fmt.audio_format == 0xFFFEu) {
    if (size < 40) {
      return Status::error(StatusCode::IoError, "wav: extensible fmt too small");
    }
    const std::uint16_t cb_size = static_cast<std::uint16_t>(payload[16] | (payload[17] << 8));
    if (cb_size < 22) {
      return Status::error(StatusCode::IoError, "wav: extensible cbSize < 22");
    }
    // SubFormat GUID: the first two bytes (little-endian) carry the format code.
    out.code = static_cast<std::uint16_t>(payload[24] | (payload[25] << 8));
  }
  return Status::OK();
}

// Decode n interleaved samples; returns false for combos we do not support.
bool decode_pcm_samples(std::uint16_t code, int bps, const std::uint8_t* pcm, std::size_t n,
                        float* out) {
  if (code == 1 && bps == 16) {
    // Byte assembly, not reinterpret_cast: the pcm pointer comes from the
    // file buffer with no alignment guarantee (unaligned int16 reads are
    // UB), and it is endian-independent the same way the 24-bit path is.
    for (std::size_t i = 0; i < n; ++i) {
      const std::uint8_t* p = pcm + i * 2;
      int v = static_cast<int>(p[0]) | (static_cast<int>(p[1]) << 8);
      if ((v & 0x8000) != 0) {
        v -= 0x10000;  // sign-extend the 16-bit value
      }
      out[i] = static_cast<float>(v) / 32768.f;
    }
  } else if (code == 1 && bps == 24) {
    for (std::size_t i = 0; i < n; ++i) {
      const std::uint8_t* p = pcm + i * 3;
      std::int32_t v = static_cast<std::int32_t>(p[0]) | (static_cast<std::int32_t>(p[1]) << 8) |
                       (static_cast<std::int32_t>(p[2]) << 16);
      if ((v & 0x800000) != 0) {
        v -= 0x1000000;  // sign-extend the 24-bit value
      }
      out[i] = static_cast<float>(v) / 8388608.f;
    }
  } else if (code == 3 && bps == 32) {
    std::memcpy(out, pcm, n * sizeof(float));
  } else if (code == 1 && bps == 32) {
    // Assemble the uint32 bytewise (aligned, endian-independent), then
    // memcpy into the int32: a static_cast of values past INT32_MAX is
    // implementation-defined, memcpy is not.
    for (std::size_t i = 0; i < n; ++i) {
      const std::uint8_t* p = pcm + i * 4;
      const std::uint32_t u = static_cast<std::uint32_t>(p[0]) |
                              (static_cast<std::uint32_t>(p[1]) << 8) |
                              (static_cast<std::uint32_t>(p[2]) << 16) |
                              (static_cast<std::uint32_t>(p[3]) << 24);
      std::int32_t v;
      std::memcpy(&v, &u, sizeof(v));
      out[i] = static_cast<float>(v) / 2147483648.f;
    }
  } else if (code == 1 && bps == 8) {
    for (std::size_t i = 0; i < n; ++i) {
      out[i] = (static_cast<float>(pcm[i]) - 128.f) / 128.f;
    }
  } else {
    return false;
  }
  return true;
}

// Shared post-parse validation: AudioFormat + frame layout of the data chunk.
Status frame_layout(const WavFormatInfo& info, std::uint32_t data_size, AudioFormat& af,
                    int& frame_bytes, int& n_frames) {
  af.sample_rate = static_cast<int>(info.fmt.sample_rate);
  af.num_channels = static_cast<int>(info.fmt.num_channels);
  if (af.num_channels == 0 || af.sample_rate == 0) {
    return Status::error(StatusCode::IoError, "wav: bad format fields");
  }
  const int bps = info.fmt.bits_per_sample;
  if (bps != 8 && bps != 16 && bps != 24 && bps != 32) {
    return Status::error(StatusCode::IoError, "wav: unsupported bit depth");
  }
  frame_bytes = af.num_channels * (bps / 8);
  if (frame_bytes <= 0 || data_size % static_cast<std::uint32_t>(frame_bytes) != 0) {
    return Status::error(StatusCode::IoError, "wav: bad data size");
  }
  const std::uint64_t frames =
      static_cast<std::uint64_t>(data_size) / static_cast<std::uint32_t>(frame_bytes);
  if (frames > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
    // static_cast<int> would wrap negative and AudioBuffer's constructor
    // would throw past StatusOr/C ABI (review-2026-12 FB-6).
    return Status::error(StatusCode::IoError, "wav: data chunk too large");
  }
  n_frames = static_cast<int>(frames);
  return Status::OK();
}

StatusOr<AudioBuffer> decode_wav_bytes(const std::uint8_t* data, std::size_t size) {
  if (size < sizeof(RiffHeader) + sizeof(ChunkHeader) + sizeof(FmtChunk)) {
    return Status::error(StatusCode::IoError, "wav: too small");
  }

  const auto* riff = reinterpret_cast<const RiffHeader*>(data);
  if (!id_eq(riff->riff, "RIFF") || !id_eq(riff->wave, "WAVE")) {
    return Status::error(StatusCode::IoError, "wav: not RIFF/WAVE");
  }

  std::size_t off = sizeof(RiffHeader);
  const std::uint8_t* fmt_payload = nullptr;
  std::uint32_t fmt_size = 0;
  const std::uint8_t* pcm = nullptr;
  std::uint32_t pcm_size = 0;

  while (off + sizeof(ChunkHeader) <= size) {
    ChunkHeader ch{};
    std::memcpy(&ch, data + off, sizeof(ch));
    off += sizeof(ch);
    if (off + ch.size > size) {
      return Status::error(StatusCode::IoError, "wav: truncated chunk");
    }
    if (id_eq(ch.id, "fmt ")) {
      fmt_payload = data + off;
      fmt_size = ch.size;
    } else if (id_eq(ch.id, "data")) {
      pcm = data + off;
      pcm_size = ch.size;
    }
    off += ch.size + (ch.size & 1u);
  }

  if (fmt_payload == nullptr || pcm == nullptr) {
    return Status::error(StatusCode::IoError, "wav: missing fmt/data");
  }

  WavFormatInfo info{};
  if (Status st = parse_fmt(fmt_payload, fmt_size, info); !st.ok()) {
    return st;
  }
  AudioFormat af;
  int frame_bytes = 0;
  int n_frames = 0;
  if (Status st = frame_layout(info, pcm_size, af, frame_bytes, n_frames); !st.ok()) {
    return st;
  }

  AudioBuffer buf(n_frames, af);
  if (!decode_pcm_samples(info.code, info.fmt.bits_per_sample, pcm,
                          static_cast<std::size_t>(buf.num_samples()), buf.data())) {
    return Status::error(StatusCode::IoError, "wav: unsupported format");
  }
  return buf;
}

// Streams only the data chunk from disk, decoding block by block, so large
// files never exist twice in memory (full bytes buffer + decoded floats).
StatusOr<AudioBuffer> read_wav_streaming(const std::string& filename) {
  std::ifstream ifs(filename, std::ios::binary);
  if (!ifs) {
    return Status::error(StatusCode::IoError, "read: cannot open " + filename);
  }
  ifs.seekg(0, std::ios::end);
  const std::uint64_t file_len = static_cast<std::uint64_t>(ifs.tellg());
  if (file_len == 0) {
    return Status::error(StatusCode::IoError, "read: empty file");
  }
  ifs.seekg(0, std::ios::beg);

  RiffHeader riff{};
  if (!ifs.read(reinterpret_cast<char*>(&riff), sizeof(riff))) {
    return Status::error(StatusCode::IoError, "wav: too small");
  }
  if (!id_eq(riff.riff, "RIFF") || !id_eq(riff.wave, "WAVE")) {
    return Status::error(StatusCode::IoError, "wav: not RIFF/WAVE");
  }

  bool have_fmt = false;
  bool have_data = false;
  WavFormatInfo info{};
  std::uint64_t data_off = 0;
  std::uint32_t data_size = 0;
  std::uint8_t fmt_payload[64];

  while (true) {
    ChunkHeader ch{};
    if (!ifs.read(reinterpret_cast<char*>(&ch), sizeof(ch))) {
      break;  // end of file (missing trailing pad byte is tolerated)
    }
    const std::uint64_t off = static_cast<std::uint64_t>(ifs.tellg());
    if (off + ch.size > file_len) {
      return Status::error(StatusCode::IoError, "wav: truncated chunk");
    }
    if (id_eq(ch.id, "fmt ")) {
      const std::uint32_t n = std::min<std::uint32_t>(ch.size, sizeof(fmt_payload));
      if (!ifs.read(reinterpret_cast<char*>(fmt_payload), static_cast<std::streamsize>(n))) {
        return Status::error(StatusCode::IoError, "wav: truncated chunk");
      }
      if (Status st = parse_fmt(fmt_payload, n, info); !st.ok()) {
        return st;
      }
      have_fmt = true;
    } else if (id_eq(ch.id, "data")) {
      data_off = off;
      data_size = ch.size;
      have_data = true;
    }
    ifs.seekg(static_cast<std::streamoff>(off + ch.size + (ch.size & 1u)));
  }

  if (!have_fmt || !have_data) {
    return Status::error(StatusCode::IoError, "wav: missing fmt/data");
  }

  AudioFormat af;
  int frame_bytes = 0;
  int n_frames = 0;
  if (Status st = frame_layout(info, data_size, af, frame_bytes, n_frames); !st.ok()) {
    return st;
  }

  AudioBuffer buf(n_frames, af);
  constexpr std::size_t kBlockBytes = 65536;
  const std::size_t block_frames =
      std::max<std::size_t>(1, kBlockBytes / static_cast<std::size_t>(frame_bytes));
  std::vector<std::uint8_t> scratch(block_frames * static_cast<std::size_t>(frame_bytes));

  ifs.clear();
  ifs.seekg(static_cast<std::streamoff>(data_off));
  int done_frames = 0;
  while (done_frames < n_frames) {
    const int take = static_cast<int>(
        std::min<std::size_t>(block_frames, static_cast<std::size_t>(n_frames - done_frames)));
    if (!ifs.read(reinterpret_cast<char*>(scratch.data()),
                  static_cast<std::streamsize>(take) * frame_bytes)) {
      return Status::error(StatusCode::IoError, "wav: truncated data");
    }
    if (!decode_pcm_samples(info.code, info.fmt.bits_per_sample, scratch.data(),
                            static_cast<std::size_t>(take) * af.num_channels,
                            buf.data() + static_cast<std::size_t>(done_frames) * af.num_channels)) {
      return Status::error(StatusCode::IoError, "wav: unsupported format");
    }
    done_frames += take;
  }
  return buf;
}

Status write_wav_file(const std::string& path, const AudioBuffer& buffer, int bits) {
  if (buffer.empty()) {
    return Status::error(StatusCode::InvalidArg, "write: empty buffer");
  }
  if (bits != 16 && bits != 24 && bits != 32) {
    return Status::error(StatusCode::InvalidArg, "write: bits must be 16, 24 or 32");
  }

  const int ch = buffer.num_channels();
  const int frames = buffer.num_frames();
  const int bytes_per_sample = bits / 8;
  // The RIFF chunk sizes are uint32: reject buffers whose PCM payload
  // cannot be expressed there instead of wrapping around and writing a
  // corrupt header (review-2026-12 FB-6). 44 = header overhead.
  constexpr std::uint64_t kMaxDataSize =
      static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()) - 44u;
  const std::uint64_t needed =
      static_cast<std::uint64_t>(frames) * static_cast<std::uint64_t>(ch) *
      static_cast<std::uint64_t>(bytes_per_sample);
  if (needed > kMaxDataSize) {
    return Status::error(StatusCode::InvalidArg, "write: buffer exceeds the WAV size limit");
  }
  const std::uint32_t data_size = static_cast<std::uint32_t>(needed);

  std::vector<std::uint8_t> pcm(data_size);
  if (bits == 16) {
    auto* s = reinterpret_cast<std::int16_t*>(pcm.data());
    for (std::size_t i = 0; i < buffer.num_samples(); ++i) {
      float v = std::max(-1.f, std::min(1.f, buffer.data()[i]));
      s[i] = static_cast<std::int16_t>(std::lrintf(v * 32767.f));
    }
  } else if (bits == 24) {
    for (std::size_t i = 0; i < buffer.num_samples(); ++i) {
      float v = std::max(-1.f, std::min(1.f, buffer.data()[i]));
      const std::int32_t s = static_cast<std::int32_t>(std::lrintf(v * 8388607.f));
      const std::uint32_t u = static_cast<std::uint32_t>(s) & 0xFFFFFFu;
      pcm[i * 3 + 0] = static_cast<std::uint8_t>(u);
      pcm[i * 3 + 1] = static_cast<std::uint8_t>(u >> 8);
      pcm[i * 3 + 2] = static_cast<std::uint8_t>(u >> 16);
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

  // Atomic replace: write "<path>.tmp", flush, close, then rename over the
  // target — a crash or full disk mid-write leaves the previous file intact.
  const std::string tmp = path + ".tmp";
  {
    std::ofstream ofs(tmp, std::ios::binary);
    if (!ofs) {
      return Status::error(StatusCode::IoError, "write: cannot open file");
    }
    ofs.write(reinterpret_cast<const char*>(&riff), sizeof(riff));
    ofs.write(reinterpret_cast<const char*>(&fmt_hdr), sizeof(fmt_hdr));
    ofs.write(reinterpret_cast<const char*>(&fmt), sizeof(fmt));
    ofs.write(reinterpret_cast<const char*>(&data_hdr), sizeof(data_hdr));
    ofs.write(reinterpret_cast<const char*>(pcm.data()), static_cast<std::streamsize>(pcm.size()));
    ofs.flush();
    if (!ofs) {
      std::remove(tmp.c_str());
      return Status::error(StatusCode::IoError, "write: failed");
    }
  }
  if (std::rename(tmp.c_str(), path.c_str()) != 0) {
    std::remove(tmp.c_str());
    return Status::error(StatusCode::IoError, "write: cannot replace file");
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
    return decode_wav_bytes(data, size);
  }
  return Status::error(StatusCode::NotImplemented,
                       "decodeMemory: only WAV is implemented in-tree (ext=" + ext + ")");
}

StatusOr<AudioBuffer> read(const std::string& filename) {
  const std::string ext = extension_of(filename);
  if (ext == ".wav" || ext.empty()) {
    return read_wav_streaming(filename);
  }
  return Status::error(StatusCode::NotImplemented,
                       "read: only WAV is implemented in-tree (ext=" + ext + ")");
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
