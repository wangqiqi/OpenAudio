// Opus decode via libopus (BSD-3), enabled with WITH_OPUS. .opus files are
// Ogg-muxed; the container layer here is a minimal in-tree Ogg page parser
// restricted to the Ogg-Opus mapping subset. Chosen over opusfile (also
// BSD-3) to avoid pulling in libogg as a second external dependency and to
// keep the in-tree-first policy; there is no page-CRC verification, but
// opus_decode validates every packet, so corrupt input fails loudly instead
// of passing silently. Implementation unit only: libopus headers link
// privately here and never leak into public headers (AGENTS.md hard rule 3).
// Opus always decodes to 48 kHz.

#include "codecs_internal.hpp"

#include <opus/opus.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace oa {
namespace audiocodecs {
namespace {

constexpr std::size_t kOggHeaderSize = 27;
constexpr int kOpusNativeRate = 48000;
constexpr int kMaxPacketSamples = 5760;  // 120 ms at 48 kHz (opus_decode max)
constexpr std::size_t kOpusHeadSize = 19;

uint16_t read_le16(const std::uint8_t* p) {
  return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) |
                               (static_cast<uint16_t>(p[1]) << 8));
}

uint32_t read_le32(const std::uint8_t* p) {
  return static_cast<uint32_t>(static_cast<uint32_t>(p[0])) |
         (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

std::uint64_t read_le64(const std::uint8_t* p) {
  return static_cast<std::uint64_t>(read_le32(p)) |
         (static_cast<std::uint64_t>(read_le32(p + 4)) << 32);
}

struct OpusStream {
  int channels = 0;
  int pre_skip = 0;
  OpusDecoder* decoder = nullptr;
  std::vector<float> pcm;        // interleaved, still containing pre-skip
  std::vector<float> scratch;    // per-packet decode buffer
  std::string error;
  bool head_seen = false;
  bool granule_seen = false;     // last page granule (48 kHz PCM samples)
  std::uint64_t granule_end = 0;

  ~OpusStream() {
    if (decoder != nullptr) {
      opus_decoder_destroy(decoder);
    }
  }

  bool decode_packet(const std::uint8_t* data, std::size_t size) {
    if (!head_seen) {
      if (size < kOpusHeadSize || std::memcmp(data, "OpusHead", 8) != 0) {
        error = "opus: first packet is not an OpusHead";
        return false;
      }
      if (data[8] >= 16) {
        error = "opus: unsupported OpusHead version";
        return false;
      }
      channels = static_cast<int>(data[9]);
      pre_skip = static_cast<int>(read_le16(data + 10));
      // bytes 12-15 input sample rate, 16-17 output gain, 18 mapping family:
      // informational for decode; the decoder is created at the fixed 48 kHz
      // native rate and no gain is applied (subset note).
      if (channels < 1 || channels > 2) {
        error = "opus: unsupported channel count";
        return false;
      }
      int err = 0;
      decoder = opus_decoder_create(kOpusNativeRate, channels, &err);
      if (decoder == nullptr || err != OPUS_OK) {
        error = "opus: decoder create failed";
        return false;
      }
      scratch.resize(static_cast<std::size_t>(kMaxPacketSamples) * channels);
      head_seen = true;
      return true;
    }
    if (size >= 8 && std::memcmp(data, "OpusTags", 8) == 0) {
      // Second header packet (vorbis comment) — metadata, not audio.
      return true;
    }
    const int n = opus_decode_float(decoder, size == 0 ? nullptr : data,
                                    static_cast<opus_int32>(size), scratch.data(),
                                    kMaxPacketSamples, 0);
    if (n < 0) {
      error = "opus: corrupt packet (opus error " + std::to_string(n) + ")";
      return false;
    }
    pcm.insert(pcm.end(), scratch.begin(), scratch.begin() + static_cast<std::ptrdiff_t>(n) * channels);
    return true;
  }
};

// Minimal Ogg page walk over the first logical stream; calls
// stream.decode_packet per complete packet. Returns false on malformed
// container data or decode failure (stream.error carries the reason).
bool ogg_walk_packets(const std::uint8_t* data, std::size_t size, OpusStream& stream) {
  std::size_t off = 0;
  bool seen_bos = false;
  std::uint32_t stream_serial = 0;
  std::vector<std::uint8_t> pending;  // packet bytes continued across pages

  while (off + kOggHeaderSize <= size) {
    if (std::memcmp(data + off, "OggS", 4) != 0) {
      stream.error = "opus: ogg capture pattern lost";
      return false;
    }
    if (data[off + 4] != 0) {
      stream.error = "opus: unsupported ogg stream structure version";
      return false;
    }
    const std::uint8_t header_type = data[off + 5];
    const std::uint64_t granule = read_le64(data + off + 6);
    const std::uint32_t serial = read_le32(data + off + 14);
    const std::uint8_t seg_count = data[off + 26];
    const std::size_t seg_table_off = off + kOggHeaderSize;
    if (seg_table_off + seg_count > size) {
      stream.error = "opus: truncated ogg page";
      return false;
    }
    if (!seen_bos) {
      if ((header_type & 0x02) == 0) {
        stream.error = "opus: first ogg page is not a BOS page";
        return false;
      }
      seen_bos = true;
      stream_serial = serial;
    } else if (serial != stream_serial) {
      break;  // end of the first logical stream (chained/muxed data ignored)
    }
    // Opus mapping: granule is the absolute 48 kHz PCM sample count reached
    // by this page; the last non-empty page's value ends the stream.
    if (granule > 0) {
      stream.granule_end = granule;
      stream.granule_seen = true;
    }

    std::size_t payload = seg_table_off + seg_count;
    for (std::uint8_t i = 0; i < seg_count; ++i) {
      const std::uint8_t seg_len = data[seg_table_off + i];
      if (payload + seg_len > size) {
        stream.error = "opus: truncated ogg page payload";
        return false;
      }
      pending.insert(pending.end(), data + payload, data + payload + seg_len);
      payload += seg_len;
      if (seg_len < 255) {
        // A segment shorter than 255 bytes terminates the packet.
        if (!stream.decode_packet(pending.data(), pending.size())) {
          return false;
        }
        pending.clear();
      }
    }
    off = payload;
  }
  if (!pending.empty()) {
    stream.error = "opus: truncated final ogg packet";
    return false;
  }
  return true;
}

// Shared tail: trim OpusHead pre_skip (and encoder tail padding beyond the
// final granule position), then reshape into an AudioBuffer at 48 kHz.
StatusOr<AudioBuffer> finish_opus(OpusStream& stream, const char* ctx_prefix) {
  if (!stream.error.empty()) {
    return Status::error(StatusCode::IoError, std::string(ctx_prefix) + stream.error);
  }
  if (!stream.head_seen) {
    return Status::error(StatusCode::IoError, std::string(ctx_prefix) + "opus: no OpusHead");
  }
  const std::size_t channels_sz = static_cast<std::size_t>(stream.channels);
  const std::uint64_t raw_samples = stream.pcm.size() / channels_sz;
  const std::uint64_t total =
      stream.granule_seen ? std::min<std::uint64_t>(stream.granule_end, raw_samples) : raw_samples;
  if (total <= static_cast<std::uint64_t>(stream.pre_skip)) {
    return Status::error(StatusCode::IoError,
                         std::string(ctx_prefix) + "opus: pre-skip exceeds decoded audio");
  }
  const std::size_t skip =
      static_cast<std::size_t>(stream.pre_skip) * channels_sz;
  const long frames =
      static_cast<long>((total - static_cast<std::uint64_t>(stream.pre_skip)));
  if (frames == 0) {
    return Status::error(StatusCode::IoError, std::string(ctx_prefix) + "opus: no audio frames");
  }
  if (frames > static_cast<long>(std::numeric_limits<int>::max())) {
    // Same int-frame ceiling as the WAV/MP3/OGG/FLAC paths (review-2026-12 FB-6).
    return Status::error(StatusCode::IoError, std::string(ctx_prefix) + "opus: stream too large");
  }
  AudioFormat af;
  af.sample_rate = kOpusNativeRate;
  af.num_channels = stream.channels;
  AudioBuffer buf(static_cast<int>(frames), af);
  std::copy(stream.pcm.begin() + static_cast<std::ptrdiff_t>(skip),
            stream.pcm.begin() + static_cast<std::ptrdiff_t>(skip +
                static_cast<std::size_t>(frames) * stream.channels),
            buf.data());
  return buf;
}

StatusOr<AudioBuffer> decode_opus_ogg(const std::uint8_t* data, std::size_t size) {
  OpusStream stream;
  if (!ogg_walk_packets(data, size, stream)) {
    return Status::error(StatusCode::IoError,
                         std::string("decodeMemory: ") +
                             (stream.error.empty() ? std::string("opus: invalid stream")
                                                   : stream.error));
  }
  return finish_opus(stream, "decodeMemory: ");
}

}  // namespace

StatusOr<AudioBuffer> decode_opus_bytes(const std::uint8_t* data, std::size_t size) {
  return decode_opus_ogg(data, size);
}

StatusOr<AudioBuffer> read_opus_file(const std::string& filename) {
  // Minimal-subset trade-off: the compressed bytes load whole, then decode
  // (same shape as the FLAC memory path). Files are Ogg-Opus and small in
  // practice; a streaming demuxer would be a follow-up if profiling asks.
  std::ifstream ifs(filename, std::ios::binary);
  if (!ifs) {
    return Status::error(StatusCode::IoError, "read: cannot open " + filename);
  }
  std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(ifs)),
                                  std::istreambuf_iterator<char>());
  if (bytes.empty()) {
    return Status::error(StatusCode::IoError, "read: empty file");
  }
  OpusStream stream;
  if (!ogg_walk_packets(bytes.data(), bytes.size(), stream)) {
    return Status::error(StatusCode::IoError,
                         std::string("read: ") +
                             (stream.error.empty() ? std::string("opus: invalid stream")
                                                   : stream.error));
  }
  return finish_opus(stream, "read: ");
}

}  // namespace audiocodecs
}  // namespace oa
