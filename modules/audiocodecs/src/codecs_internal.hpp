#pragma once

// Internal wiring shared by the audiocodecs source files. Not installed —
// the public API lives in <oa/audiocodecs/io.hpp>.

#include <oa/audiocodecs/io.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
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

// --- Shared WAV parsing primitives (SPRINT-013 TASK-361) --------------------
// Moved out of wav_io.cpp's anonymous namespace so the streaming reader
// (stream.cpp) shares the exact same parse/validation/conversion logic as
// the whole-buffer paths — pure move, bodies unchanged (golden-verified).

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

// Parsed "fmt " payload with the effective wave format code resolved
// (WAVE_FORMAT_EXTENSIBLE is collapsed to its SubFormat code).
struct WavFormatInfo {
  FmtChunk fmt{};
  std::uint16_t code = 1;
};

Status parse_wav_fmt(const std::uint8_t* payload, std::uint32_t size, WavFormatInfo& out);
Status wav_frame_layout(const WavFormatInfo& info, std::uint32_t data_size, AudioFormat& af,
                        int& frame_bytes, int& n_frames);
bool decode_wav_pcm_samples(std::uint16_t code, int bps, const std::uint8_t* pcm, std::size_t n,
                            float* out);

// --- stb_vorbis setup-buffer ceiling (moved from ogg_io.cpp, SPRINT-013) ----
// SPRINT-011 (TASK-357): hard ceiling for every stb_vorbis-internal
// allocation (setup + decode temp), served from one fixed buffer via the
// public stb_vorbis_alloc API. A crafted comment header can claim ~2 GB
// string lengths; stb's malloc path overcommits and its EOF-blind fill
// loop then touches every page — the CI OOM artifact oom-fe97affa drove
// 2.05 GB peak RSS from 2497 bytes. With a fixed buffer the overflow
// returns NULL before any touch, and every stb setup allocation site
// checks NULL -> VORBIS_outofmem -> clean rejection. 64 MB = 4.6x the
// legitimate worst case (setup < 5 MB + residue decode temp <= 8.4 MB,
// structurally bounded by part_size <= max_vector); a too-small buffer
// would hit stb's unchecked make_block_array NULLs on exotic-but-legal
// streams (crash), so the margin errs generous. Re-review trigger: any
// stb_vorbis.c version change (ROADMAP ledger). SPRINT-013 moved both to
// here so the streaming reader shares the exact same ceiling.
constexpr int kStbAllocBufferBytes = 64 * 1024 * 1024;  // 67108864

// Low-2 guard (ROADMAP FOLLOWUP-OGG-NEARCAP; SPRINT-011 review Low-2):
// stb's decode-time residue temp goes through temp_block_array →
// make_block_array (stb_vorbis.c:2145) with NO NULL check — a stream whose
// setup consumption lands close enough to the cap that the decode temp
// collides with the setup region crashes instead of rejecting cleanly.
// Structural decode-temp bound (SPRINT-011 TASK-357 evidence, probed):
// channels(≤16) × part_read(≤65536) × 8 B = 8 MiB. The probe budget below
// = cap − bound − 1 MiB margin: a stream stb accepts within it has
// provably bounded setup, so decode temps can never collide with the setup
// region inside the cap. Legitimate worst-case setup is <5 MB (same
// evidence), so the probe never rejects a legitimate stream. All four stb
// open sites (ogg_io memory/file, stream memory/file) probe before the
// real open — see the per-TU stb_probe_setup_budget_* helpers.
constexpr std::size_t kStbMaxDecodeTempBytes = 16ull * 65536ull * 8ull;  // 8388608
constexpr std::size_t kStbSetupProbeMarginBytes = 1ull << 20;            // 1048576
constexpr std::size_t kStbSetupProbeBytes =
    kStbAllocBufferBytes - kStbMaxDecodeTempBytes - kStbSetupProbeMarginBytes;  // 57671680

// Rejection status for a near-cap probe failure. The message still names
// the full cap — the pinned OOM regression contract (oom_repro needles
// "67108864") must keep matching.
inline Status stb_nearcap_rejection(const char* ctx) {
  return Status::error(StatusCode::OutOfMemory,
                       std::string(ctx) +
                           "ogg: stb_vorbis header setup exceeds the safe budget "
                           "of the " + std::to_string(kStbAllocBufferBytes) +
                           "-byte cap (near-cap rejection)");
}

// The buffer must outlive the stb handle (stb points into it for the whole
// decode). nullptr on bad_alloc (caller maps to OutOfMemory) — an exception
// must not cross the StatusOr boundary.
inline std::unique_ptr<char[]> make_stb_setup_buffer() {
  try {
    return std::unique_ptr<char[]>(new char[kStbAllocBufferBytes]);
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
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
