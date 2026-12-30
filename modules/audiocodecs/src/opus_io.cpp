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

#include <oa_internal/atomic_write.hpp>

#include <opus/opus.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace oa {
namespace audiocodecs {
namespace {

constexpr std::size_t kOggHeaderSize = 27;
constexpr int kOpusNativeRate = 48000;
constexpr int kMaxPacketSamples = 5760;  // 120 ms at 48 kHz (opus_decode max)
constexpr std::size_t kOpusHeadSize = 19;
constexpr int kOpusPreSkip = 312;        // libopus encoder lookahead @ 48 kHz
constexpr int kEncodeFrameSamples = 960; // 20 ms @ 48 kHz
// Ceiling for a single logical packet accumulated across ogg pages. A legal
// Opus packet is at most a few kB; 1 MiB is far above any real packet and
// bounds the memory a hostile 255-byte-segment chain can drive (S-6).
constexpr std::size_t kMaxPendingBytes = 1u << 20;

std::uint32_t ogg_crc32(const std::uint8_t* data, std::size_t n) {
  // Ogg CRC-32: poly 0x04c11db7, MSB-first, init 0, no final XOR.
  static const std::uint32_t* table = [] {
    static std::uint32_t t[256];
    for (std::uint32_t i = 0; i < 256; ++i) {
      std::uint32_t r = i << 24;
      for (int b = 0; b < 8; ++b) {
        r = (r & 0x80000000u) != 0 ? ((r << 1) ^ 0x04c11db7u) : (r << 1);
      }
      t[i] = r;
    }
    return t;
  }();
  std::uint32_t crc = 0;
  for (std::size_t i = 0; i < n; ++i) {
    crc = (crc << 8) ^ table[((crc >> 24) & 0xFFu) ^ data[i]];
  }
  return crc;
}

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
  bool cap_exceeded = false;  // SPRINT-010: pcm accumulation hit the decode cap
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
    // SPRINT-010 (TASK-355): early stop. kMaxPendingBytes bounds ONE packet
    // (S-6), but a stream of many small packets could otherwise accumulate
    // pcm without bound; finish_opus's granule min() trims, it does not
    // bound the accumulation.
    const std::size_t add = static_cast<std::size_t>(n) * static_cast<std::size_t>(channels);
    if (pcm.size() + add > kMaxDecodedPcmBytes / sizeof(float)) {
      cap_exceeded = true;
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
      // A packet continues across pages only until a segment < 255 bytes
      // terminates it; a hostile file can chain 255-byte segments forever to
      // grow `pending` without bound (OOM). Cap it well above any legal Opus
      // packet (max 1276 bytes/frame) and reject the stream when exceeded.
      if (pending.size() > kMaxPendingBytes) {
        stream.error = "opus: ogg packet exceeds pending cap";
        return false;
      }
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
  if (!decoded_pcm_within_cap(static_cast<std::uint64_t>(frames), stream.channels)) {
    // SPRINT-010: pre-allocation re-check (the packet guard above bounds
    // it; this keeps the allocation site self-defending).
    return Status::error(StatusCode::OutOfMemory,
                         std::string(ctx_prefix) + "opus: " + decoded_pcm_cap_message());
  }
  AudioFormat af;
  af.sample_rate = kOpusNativeRate;
  af.num_channels = stream.channels;
  // SPRINT-013 (TASK-362): steal stream.pcm with the pre-skip offset instead
  // of copying the [skip, skip + frames*ch) slice into a second buffer. The
  // adopted buffer's data() is offset-adjusted (the view_shared ROI model), so
  // the pre-skip prefix and any granule-trimmed tail stay owned but unused.
  // Numerically identical (same samples, same order); the cap check above is
  // untouched, so the reject contract is unchanged.
  return AudioBuffer::adopt(std::move(stream.pcm), static_cast<int>(frames), af, skip);
}

StatusOr<AudioBuffer> decode_opus_ogg(const std::uint8_t* data, std::size_t size) {
  OpusStream stream;
  if (!ogg_walk_packets(data, size, stream)) {
    if (stream.cap_exceeded) {
      return Status::error(StatusCode::OutOfMemory,
                           "decodeMemory: opus: " + decoded_pcm_cap_message());
    }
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
    if (stream.cap_exceeded) {
      return Status::error(StatusCode::OutOfMemory, "read: opus: " + decoded_pcm_cap_message());
    }
    return Status::error(StatusCode::IoError,
                         std::string("read: ") +
                             (stream.error.empty() ? std::string("opus: invalid stream")
                                                   : stream.error));
  }
  return finish_opus(stream, "read: ");
}

// --- encode side ---

void append_le16(std::vector<std::uint8_t>& v, std::uint16_t x) {
  v.push_back(static_cast<std::uint8_t>(x));
  v.push_back(static_cast<std::uint8_t>(x >> 8));
}

void append_le32(std::vector<std::uint8_t>& v, std::uint32_t x) {
  for (int i = 0; i < 4; ++i) {
    v.push_back(static_cast<std::uint8_t>((x >> (8 * i)) & 0xFF));
  }
}

// One packet per page (legal Ogg; keeps the muxer minimal — a packing loop
// that fills pages to lacing limits would be a size follow-up). A packet
// must fit one page's lacing (65025 bytes); opus packets stay far below.
void append_ogg_page(std::vector<std::uint8_t>& out, std::uint8_t header_type,
                     std::uint64_t granule, std::uint32_t serial, std::uint32_t seq,
                     const std::uint8_t* packet, std::size_t size) {
  const std::size_t page_start = out.size();
  const std::size_t seg_count = size / 255 + 1;
  out.insert(out.end(), {'O', 'g', 'g', 'S', 0});
  out.push_back(header_type);
  for (int i = 0; i < 8; ++i) {
    out.push_back(static_cast<std::uint8_t>((granule >> (8 * i)) & 0xFF));
  }
  append_le32(out, serial);
  append_le32(out, seq);
  append_le32(out, 0);  // CRC placeholder, filled below
  out.push_back(static_cast<std::uint8_t>(seg_count));
  for (std::size_t i = 0; i < seg_count; ++i) {
    const std::size_t rem = size - i * 255;
    out.push_back(static_cast<std::uint8_t>(rem >= 255 ? 255 : rem));
  }
  out.insert(out.end(), packet, packet + size);
  const std::uint32_t crc = ogg_crc32(out.data() + page_start, out.size() - page_start);
  std::copy(reinterpret_cast<const std::uint8_t*>(&crc),
            reinterpret_cast<const std::uint8_t*>(&crc) + 4, out.data() + page_start + 22);
}

// Linear interpolation to the 48 kHz Opus native rate (channel-interleaved).
std::vector<float> resample_to_48k(const AudioBuffer& buffer) {
  const int ch = buffer.num_channels();
  const std::size_t in_frames = static_cast<std::size_t>(buffer.num_frames());
  if (buffer.sample_rate() == kOpusNativeRate) {
    return std::vector<float>(buffer.data(), buffer.data() + buffer.num_samples());
  }
  const std::size_t out_frames =
      static_cast<std::size_t>(std::lround(static_cast<double>(in_frames) * kOpusNativeRate /
                                           static_cast<double>(buffer.sample_rate())));
  const double step = static_cast<double>(buffer.sample_rate()) / kOpusNativeRate;
  std::vector<float> out(out_frames * static_cast<std::size_t>(ch), 0.0f);
  for (std::size_t j = 0; j < out_frames; ++j) {
    const double pos = static_cast<double>(j) * step;
    const std::size_t i0 = static_cast<std::size_t>(pos);
    const std::size_t i1 = std::min(i0 + 1, in_frames - 1);
    const float frac = static_cast<float>(pos - static_cast<double>(i0));
    for (int c = 0; c < ch; ++c) {
      out[j * ch + c] = buffer.data()[i0 * ch + c] * (1.0f - frac) +
                        buffer.data()[i1 * ch + c] * frac;
    }
  }
  return out;
}

Status write_opus_file(const std::string& path, const AudioBuffer& buffer, int bitrate_kbps) {
  if (buffer.empty()) {
    return Status::error(StatusCode::InvalidArg, "write: empty buffer");
  }
  const int ch = buffer.num_channels();
  if (ch < 1 || ch > 2) {
    return Status::error(StatusCode::InvalidArg, "write: opus: only mono/stereo supported");
  }
  if (buffer.sample_rate() <= 0) {
    return Status::error(StatusCode::InvalidArg, "write: opus: bad sample rate");
  }
  if (bitrate_kbps < 6 || bitrate_kbps > 512) {
    return Status::error(StatusCode::InvalidArg, "write: opus: bitrate kbps must be 6..512");
  }

  int err = OPUS_OK;
  OpusEncoder* encoder = opus_encoder_create(kOpusNativeRate, ch, OPUS_APPLICATION_AUDIO, &err);
  if (encoder == nullptr || err != OPUS_OK) {
    return Status::error(StatusCode::IoError, "write: opus: encoder create failed");
  }
  opus_encoder_ctl(encoder, OPUS_SET_BITRATE(bitrate_kbps * 1000));

  const std::vector<float> pcm = resample_to_48k(buffer);
  const std::size_t out_frames = pcm.size() / static_cast<std::size_t>(ch);

  // Header packets: OpusHead (pre-skip 312) + minimal OpusTags. Built purely
  // by appending (a pre-sized vector + append mix would push the fields past
  // the OpusHead field offsets).
  std::vector<std::uint8_t> opus_head;
  opus_head.reserve(kOpusHeadSize);
  opus_head.insert(opus_head.end(), {'O', 'p', 'u', 's', 'H', 'e', 'a', 'd'});
  opus_head.push_back(1);  // version
  opus_head.push_back(static_cast<std::uint8_t>(ch));
  append_le16(opus_head, static_cast<std::uint16_t>(kOpusPreSkip));
  append_le32(opus_head, static_cast<std::uint32_t>(buffer.sample_rate()));  // informational
  append_le16(opus_head, 0);  // output gain
  opus_head.push_back(0);     // channel mapping family 0
  std::vector<std::uint8_t> opus_tags;
  opus_tags.insert(opus_tags.end(), {'O', 'p', 'u', 's', 'T', 'a', 'g', 's'});
  append_le32(opus_tags, 9);  // vendor length
  opus_tags.insert(opus_tags.end(), {'O', 'p', 'e', 'n', 'A', 'u', 'd', 'i', 'o'});
  append_le32(opus_tags, 0);  // user comment count

  const std::uint32_t serial = 0x4F414F41u;  // "OAOA"
  std::vector<std::uint8_t> ogg;
  append_ogg_page(ogg, 0x02, 0, serial, 0, opus_head.data(), opus_head.size());       // BOS
  append_ogg_page(ogg, 0x00, 0, serial, 1, opus_tags.data(), opus_tags.size());

  std::vector<float> chunk(static_cast<std::size_t>(kEncodeFrameSamples) * ch, 0.0f);
  std::vector<std::uint8_t> packet(8192);
  // The codec delays the signal by the pre-skip, so the resampled tail only
  // makes it into packets if the input is zero-padded by pre-skip frames
  // (the same compensation opusenc/ffmpeg do). Granule still ends at
  // pre-skip + real frames: the decoder trims back to exactly N aligned
  // samples.
  const std::size_t padded_frames =
      out_frames + static_cast<std::size_t>(kOpusPreSkip);
  std::uint64_t granule = static_cast<std::uint64_t>(kOpusPreSkip);
  std::uint32_t seq = 2;
  bool encode_ok = true;
  for (std::size_t pos = 0; pos < padded_frames;
       pos += static_cast<std::size_t>(kEncodeFrameSamples)) {
    const std::size_t take =
        std::min(static_cast<std::size_t>(kEncodeFrameSamples), padded_frames - pos);
    std::fill(chunk.begin(), chunk.end(), 0.0f);
    const std::size_t real = std::min(take, out_frames - std::min(pos, out_frames));
    if (real > 0) {
      std::copy(pcm.begin() + static_cast<std::ptrdiff_t>(pos * ch),
                pcm.begin() + static_cast<std::ptrdiff_t>((pos + real) * ch), chunk.begin());
    }
    const int n = opus_encode_float(encoder, chunk.data(), kEncodeFrameSamples, packet.data(),
                                    static_cast<opus_int32>(packet.size()));
    if (n < 0) {
      encode_ok = false;
      break;
    }
    granule += std::min(take, out_frames - std::min(pos, out_frames));
    const bool last = pos + take >= padded_frames;
    append_ogg_page(ogg, last ? 0x04 : 0x00, granule, serial, seq++, packet.data(),
                    static_cast<std::size_t>(n));
  }
  opus_encoder_destroy(encoder);
  if (!encode_ok) {
    return Status::error(StatusCode::IoError, "write: opus: encode failed");
  }

  // Atomic replace via the shared helper — same pattern and wording as
  // the WAV writer, which uses the same core call (TASK-343 folded this
  // last inline copy into internal/oa_internal/atomic_write.hpp; the
  // openmode intentionally keeps this path's historical `binary`-only
  // flags).
  return internal::atomic_write_with(
      path, std::ios::binary,
      internal::AtomicWriteMessages{"write: cannot open file",
                                    "write: failed",
                                    "write: cannot replace file"},
      [&ogg](std::ostream& ofs) {
        ofs.write(reinterpret_cast<const char*>(ogg.data()),
                  static_cast<std::streamsize>(ogg.size()));
      });
}

}  // namespace audiocodecs
}  // namespace oa
