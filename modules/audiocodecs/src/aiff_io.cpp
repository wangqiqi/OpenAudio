// Apple AIFF / AIFF-C reader (in-tree, no third-party code). Big-endian
// throughout: FORM/<AIFF|AIFC> container, COMM chunk (channels, sample frames,
// sample size, 80-bit IEEE extended sample rate), SSND payload as big-endian
// PCM 8/16/24/32-bit. AIFF-C is accepted only for the uncompressed
// compressionType codes (NONE / twos / sowt); anything else reports
// NotImplemented naming the code.
//
// Streaming read() is out of scope: the payload is decoded from the full
// bytes buffer (same shape as decode_wav_bytes).

#include "codecs_internal.hpp"

#include <oa/audiocodecs/io.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace oa {
namespace audiocodecs {
namespace {

bool id_eq(const char* a, const char* b) { return std::memcmp(a, b, 4) == 0; }

std::uint32_t be32(const std::uint8_t* p) {
  return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
         (static_cast<std::uint32_t>(p[2]) << 8) | static_cast<std::uint32_t>(p[3]);
}

std::uint16_t be16(const std::uint8_t* p) {
  return static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8) | p[1]);
}

// 80-bit IEEE 754 extended (the AIFF COMM sample rate): 1 sign bit, 15-bit
// exponent with bias 16383, then an explicit integer bit followed by a
// 63-bit fraction. Decoded from the sign/exponent/fraction fields directly —
// never routed through a host float — so the result is exact for the rates
// that fit (every audio rate does).
//
//   value = mantissa * 2^(exponent - 16383 - 63),
//   mantissa = 2^63 + fraction   (the integer bit is explicit, so it is 1)
//
// Returns false for NaN/Inf encodings (exponent 0x7FFF with a non-zero
// fraction), negative/denormalized values, fractional rates, and rates that
// do not fit a positive int.
bool decode_extended_rate(const std::uint8_t* p, int& out_hz) {
  // Byte layout (big-endian): [0] sign + exponent bits 14..8, [1] exponent
  // bits 7..0, [2] integer bit + fraction bits 62..56, [3..9] fraction bits
  // 55..0. The fraction is 63 bits wide, so the top fraction bits live in the
  // low 7 bits of [2] — reading [3..10] as a 64-bit field would pull in a
  // byte that does not exist.
  const std::uint32_t exponent = static_cast<std::uint32_t>(
      ((static_cast<std::uint32_t>(p[0]) & 0x7Fu) << 8) | p[1]);
  const bool sign = (p[0] & 0x80u) != 0u;
  const bool integer_bit = (p[2] & 0x80u) != 0u;
  const std::uint64_t fraction =
      (static_cast<std::uint64_t>(p[2] & 0x7Fu) << 56) |
      (static_cast<std::uint64_t>(p[3]) << 48) |
      (static_cast<std::uint64_t>(p[4]) << 40) |
      (static_cast<std::uint64_t>(p[5]) << 32) |
      (static_cast<std::uint64_t>(p[6]) << 24) |
      (static_cast<std::uint64_t>(p[7]) << 16) |
      (static_cast<std::uint64_t>(p[8]) << 8) |
      static_cast<std::uint64_t>(p[9]);
  if (exponent == 0u && fraction == 0u && !integer_bit) {
    return false;  // zero: not a usable rate
  }
  if (exponent == 0x7FFFu) {
    return false;  // Inf / NaN
  }
  if (sign || !integer_bit) {
    return false;  // negative or denormalized: not a rate
  }
  // mantissa is the 64-bit integer (1 << 63) | fraction, i.e. the value's
  // significand scaled by 2^63; the stored value is
  //     mantissa * 2^(exponent - 16383 - 63).
  const int shift = static_cast<int>(exponent) - 16383 - 63;
  const std::uint64_t mantissa = (1ull << 63) | fraction;
  if (shift >= 0) {
    // Positive power: the result is an integer multiple of 2^shift.
    if (shift > 31) {
      return false;  // beyond any audio rate
    }
    const std::uint64_t v = mantissa << shift;
    if (v > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
      return false;
    }
    out_hz = static_cast<int>(v);
  } else if (shift >= -63) {
    // Negative power: divide by 2^-shift. Every real-world audio rate lands
    // on a whole number here (16000 = 1.953125 * 2^13, 44100 = 1.0714... *
    // 2^15). A remainder means the file stores a fractional rate — refuse
    // rather than round.
    const std::uint64_t divisor = 1ull << (-shift);
    if (mantissa % divisor != 0u) {
      return false;
    }
    out_hz = static_cast<int>(mantissa / divisor);
  } else {
    return false;  // below 1 Hz: not a sample rate
  }
  return true;
}

// COMM payload: numChannels (2), numSampleFrames (4), sampleSize (2),
// sampleRate (10 bytes, 80-bit extended) + an optional 4-byte compressionType
// tail for AIFF-C.
struct AiffFormatInfo {
  int num_channels = 0;
  std::uint32_t num_sample_frames = 0;
  int bits_per_sample = 0;
  int sample_rate = 0;
};

Status parse_comm(const std::uint8_t* payload, std::size_t size, AiffFormatInfo& out) {
  if (size < 18) {
    return Status::error(StatusCode::IoError, "aiff: bad COMM");
  }
  out.num_channels = be16(payload);
  out.num_sample_frames = be32(payload + 2);
  out.bits_per_sample = be16(payload + 6);
  if (!decode_extended_rate(payload + 8, out.sample_rate)) {
    return Status::error(StatusCode::IoError, "aiff: bad sample rate");
  }
  return Status::OK();
}

// Shared post-parse validation: AudioFormat + frame layout of the SSND payload.
Status frame_layout(const AiffFormatInfo& info, std::uint32_t pcm_size, AudioFormat& af,
                    int& frame_bytes, int& n_frames) {
  af.sample_rate = info.sample_rate;
  af.num_channels = info.num_channels;
  if (af.num_channels <= 0 || af.sample_rate <= 0) {
    return Status::error(StatusCode::IoError, "aiff: bad format fields");
  }
  const int bps = info.bits_per_sample;
  if (bps != 8 && bps != 16 && bps != 24 && bps != 32) {
    return Status::error(StatusCode::IoError, "aiff: unsupported bit depth");
  }
  frame_bytes = af.num_channels * (bps / 8);
  if (frame_bytes <= 0 || pcm_size % static_cast<std::uint32_t>(frame_bytes) != 0) {
    return Status::error(StatusCode::IoError, "aiff: bad SSND size");
  }
  const std::uint64_t frames =
      static_cast<std::uint64_t>(pcm_size) / static_cast<std::uint32_t>(frame_bytes);
  if (frames != info.num_sample_frames) {
    return Status::error(StatusCode::IoError, "aiff: SSND length disagrees with COMM");
  }
  if (frames == 0 || frames > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
    // AudioBuffer's constructor throws past StatusOr/C ABI on an empty or
    // over-int frame count (same guard as the WAV path).
    return Status::error(StatusCode::IoError, "aiff: sample frame count out of range");
  }
  if (!decoded_pcm_within_cap(frames, af.num_channels)) {
    // SPRINT-010: defence-in-depth cap, same rationale as the WAV path —
    // the COMM/SSND cross-check above pins frames to the real payload.
    return Status::error(StatusCode::OutOfMemory, "aiff: " + decoded_pcm_cap_message());
  }
  n_frames = static_cast<int>(frames);
  return Status::OK();
}

// Big-endian PCM → float32. AIFF stores 8-bit samples as unsigned (unlike
// WAV's signed 8-bit), so the 8-bit path subtracts 128 rather than 0x80 of a
// signed value; the wider widths are sign-extended from the top byte.
void decode_pcm_samples(int bps, const std::uint8_t* pcm, std::size_t n, float* out) {
  if (bps == 8) {
    for (std::size_t i = 0; i < n; ++i) {
      out[i] = (static_cast<float>(pcm[i]) - 128.f) / 128.f;
    }
  } else if (bps == 16) {
    for (std::size_t i = 0; i < n; ++i) {
      int v = static_cast<int>(be16(pcm + i * 2));
      if ((v & 0x8000) != 0) {
        v -= 0x10000;  // sign-extend the 16-bit value
      }
      out[i] = static_cast<float>(v) / 32768.f;
    }
  } else if (bps == 24) {
    for (std::size_t i = 0; i < n; ++i) {
      const std::uint8_t* p = pcm + i * 3;
      std::int32_t v = (static_cast<std::int32_t>(p[0]) << 16) |
                       (static_cast<std::int32_t>(p[1]) << 8) | static_cast<std::int32_t>(p[2]);
      if ((v & 0x800000) != 0) {
        v -= 0x1000000;  // sign-extend the 24-bit value
      }
      out[i] = static_cast<float>(v) / 8388608.f;
    }
  } else {
    for (std::size_t i = 0; i < n; ++i) {
      const std::uint8_t* p = pcm + i * 4;
      const std::uint32_t u = be32(p);
      std::int32_t v;
      std::memcpy(&v, &u, sizeof(v));  // bits-preserving; a cast would be implementation-defined
      out[i] = static_cast<float>(v) / 2147483648.f;
    }
  }
}

}  // namespace

StatusOr<AudioBuffer> decode_aiff_bytes(const std::uint8_t* data, std::size_t size) {
  // FORM header: "FORM" + uint32 size + form type ("AIFF" | "AIFC").
  if (size < 12) {
    return Status::error(StatusCode::IoError, "aiff: too small");
  }
  if (!id_eq(reinterpret_cast<const char*>(data), "FORM")) {
    return Status::error(StatusCode::IoError, "aiff: not FORM");
  }
  const bool aifc = id_eq(reinterpret_cast<const char*>(data + 8), "AIFC");
  if (!aifc && !id_eq(reinterpret_cast<const char*>(data + 8), "AIFF")) {
    return Status::error(StatusCode::IoError, "aiff: not FORM/AIFF or FORM/AIFC");
  }
  const std::uint32_t form_size = be32(data + 4);
  // FORM size counts everything after the 8-byte FORM header. Compare in 64
  // bits so a near-UINT32_MAX size cannot wrap past the guard.
  if (static_cast<std::uint64_t>(form_size) + 8u > static_cast<std::uint64_t>(size)) {
    return Status::error(StatusCode::IoError, "aiff: truncated FORM");
  }
  const std::size_t end = 8u + form_size;

  const std::uint8_t* comm = nullptr;
  std::uint32_t comm_size = 0;
  const std::uint8_t* ssnd = nullptr;
  std::uint32_t ssnd_size = 0;
  std::size_t off = 12;
  bool compression_checked = !aifc;

  while (off + 8 <= end) {
    const std::uint32_t chunk_size = be32(data + off + 4);
    const std::size_t payload = off + 8;
    // AIFF chunks are NOT word-padded (unlike RIFF): the next chunk starts
    // immediately after the payload.
    if (payload + chunk_size > end) {
      return Status::error(StatusCode::IoError, "aiff: truncated chunk");
    }
    if (id_eq(reinterpret_cast<const char*>(data + off), "COMM")) {
      if (!compression_checked) {
        // AIFF-C COMM carries a 4-byte compressionType right after the plain
        // AIFF fields; only the uncompressed codes share the AIFF layout.
        if (chunk_size < 22) {
          return Status::error(StatusCode::IoError, "aiff: bad AIFC COMM");
        }
        const char* compression = reinterpret_cast<const char*>(data + payload + 18);
        const bool uncompressed = id_eq(compression, "NONE") || id_eq(compression, "twos") ||
                                  id_eq(compression, "sowt");
        if (!uncompressed) {
          char msg[96];
          std::snprintf(msg, sizeof(msg),
                        "aiff: AIFF-C compression '%.4s' is not supported by this reader",
                        compression);
          return Status::error(StatusCode::NotImplemented, msg);
        }
        compression_checked = true;
      }
      comm = data + payload;
      comm_size = chunk_size;
    } else if (id_eq(reinterpret_cast<const char*>(data + off), "SSND")) {
      ssnd = data + payload;
      ssnd_size = chunk_size;
    }
    off = payload + chunk_size;
  }

  if (comm == nullptr || ssnd == nullptr) {
    return Status::error(StatusCode::IoError, "aiff: missing COMM/SSND");
  }

  AiffFormatInfo info{};
  if (Status st = parse_comm(comm, comm_size, info); !st.ok()) {
    return st;
  }
  if (ssnd_size < 8) {
    return Status::error(StatusCode::IoError, "aiff: bad SSND");
  }
  // SSND payload = 8-byte header (offset, blockSize — both zero in practice)
  // then the PCM bytes. A non-zero offset would shift the PCM inside the
  // chunk; refuse instead of guessing.
  const std::uint32_t data_offset = be32(ssnd);
  if (data_offset != 0u) {
    return Status::error(StatusCode::IoError, "aiff: non-zero SSND offset");
  }
  const std::uint32_t pcm_size = ssnd_size - 8u;

  AudioFormat af;
  int frame_bytes = 0;
  int n_frames = 0;
  if (Status st = frame_layout(info, pcm_size, af, frame_bytes, n_frames); !st.ok()) {
    return st;
  }

  AudioBuffer buf(n_frames, af);
  decode_pcm_samples(info.bits_per_sample, ssnd + 8, static_cast<std::size_t>(buf.num_samples()),
                     buf.data());
  return buf;
}

StatusOr<AudioBuffer> read_aiff_file(const std::string& filename) {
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
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(file_len));
  if (!ifs.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(file_len))) {
    return Status::error(StatusCode::IoError, "read: short file " + filename);
  }
  return decode_aiff_bytes(bytes.data(), bytes.size());
}

}  // namespace audiocodecs
}  // namespace oa
