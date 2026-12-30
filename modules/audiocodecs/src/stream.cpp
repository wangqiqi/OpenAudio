// Pull-based chunked decoding (SPRINT-013). Design, cap semantics and the
// per-surface audit are frozen in docs/decisions.md ("Chunked streaming
// decode — ChunkedReader pull API + frozen whole-buffer caps").
//
// This TU consumes the vendored decoders through their declarations only:
// dr_mp3 and stb_vorbis are compiled in mp3_io.cpp / ogg_io.cpp (same
// library), so no symbols are duplicated and nothing third-party reaches a
// public header (AGENTS.md hard rule 3).

#include "oa/audiocodecs/stream.hpp"

#include "codecs_internal.hpp"

#include "dr_libs/dr_mp3.h"  // declarations only (DR_MP3_IMPLEMENTATION undefined)
// stb_vorbis guards its implementation with #ifndef STB_VORBIS_HEADER_ONLY
// (the STB_VORBIS_IMPLEMENTATION macro ogg_io.cpp defines is vestigial — stb
// never references it). Defining HEADER_ONLY here yields declarations only;
// ogg_io.cpp remains the sole implementation unit and supplies the symbols.
#define STB_VORBIS_HEADER_ONLY
#include "stb/stb_vorbis.c"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <vector>

namespace oa {
namespace audiocodecs {
namespace {

bool fourcc_eq(const char* a, const char* b) { return std::memcmp(a, b, 4) == 0; }

// Interleave `frames` samples starting at src_offset from stb_vorbis's
// per-channel output pointers into dst (dst is frames*channels floats).
// Mirrors what the whole-buffer path ends up holding: for mono this is
// bit-identical to drain_stb_vorbis's contiguous outputs[0] copy.
void interleave_vorbis(float* const* outputs, int channels, int src_offset, int frames,
                       float* dst) {
  for (int i = 0; i < frames; ++i) {
    for (int c = 0; c < channels; ++c) {
      dst[static_cast<std::size_t>(i) * static_cast<std::size_t>(channels) + c] =
          outputs[c][src_offset + i];
    }
  }
}

// Low-2 guard (codecs_internal.hpp: kStbSetupProbeBytes) — same probe as the
// whole-buffer path in ogg_io.cpp: probe the header with the reduced budget
// on the SAME buffer before the real open. Probe outofmem → near-cap hostile
// stream → clean rejection; any other probe error falls through to the real
// open's canonical message.
bool stb_probe_setup_budget_memory(const std::uint8_t* data, std::size_t size, char* buf) {
  stb_vorbis_alloc probe_alloc;
  probe_alloc.alloc_buffer = buf;
  probe_alloc.alloc_buffer_length_in_bytes = kStbSetupProbeBytes;
  int probe_err = 0;
  stb_vorbis* probe =
      stb_vorbis_open_memory(data, static_cast<int>(size), &probe_err, &probe_alloc);
  if (probe == nullptr) {
    return probe_err != VORBIS_outofmem;  // other errors: defer to the real open
  }
  stb_vorbis_close(probe);
  return true;
}

bool stb_probe_setup_budget_filename(const char* filename, char* buf) {
  stb_vorbis_alloc probe_alloc;
  probe_alloc.alloc_buffer = buf;
  probe_alloc.alloc_buffer_length_in_bytes = kStbSetupProbeBytes;
  int probe_err = 0;
  stb_vorbis* probe =
      stb_vorbis_open_filename(filename, &probe_err, &probe_alloc);
  if (probe == nullptr) {
    return probe_err != VORBIS_outofmem;
  }
  stb_vorbis_close(probe);
  return true;
}

constexpr std::size_t kProbeBytes = 256;

}  // namespace

// ---------------------------------------------------------------------------
// ChunkedReader::Impl — decoder state, owned entirely by this TU.
// ---------------------------------------------------------------------------
struct ChunkedReader::Impl {
  enum class Kind { kWav, kMp3, kOgg };
  Kind kind = Kind::kWav;
  int chunk_frames = kDefaultChunkFrames;

  // Discovered stream geometry (set by the open_* helpers, mirrored to the
  // public AudioFormat by the factories).
  int sample_rate = 0;
  int num_channels = 0;

  // Source: exactly one is active. from_file selects the owned ifstream;
  // otherwise mem points at caller-owned bytes (open_memory contract).
  bool from_file = false;
  std::unique_ptr<std::ifstream> file;
  const std::uint8_t* mem = nullptr;
  std::size_t mem_size = 0;

  // WAV state.
  std::uint16_t wav_code = 1;      // resolved wave format code (EXTENSIBLE folded)
  int wav_bps = 16;
  int wav_frame_bytes = 0;
  std::uint64_t wav_frames_left = 0;
  std::vector<std::uint8_t> wav_scratch;      // one chunk of compressed bytes (file path)
  const std::uint8_t* wav_mem_pcm = nullptr;  // memory path: data-chunk base
  std::uint64_t wav_mem_consumed = 0;         // memory path: bytes decoded so far

  // MP3 state.
  drmp3 mp3{};
  bool mp3_open = false;
  std::uint64_t mp3_claimed = 0;    // drmp3_get_pcm_frame_count at open
  std::uint64_t mp3_delivered = 0;
  std::vector<float> mp3_scratch;

  // OGG state.
  stb_vorbis* ogg = nullptr;
  std::unique_ptr<char[]> ogg_setup_buf;  // 64 MB stb_vorbis_alloc buffer (SPRINT-011 cap)
  std::vector<float> ogg_scratch;         // one chunk of interleaved floats
  std::vector<float> ogg_pending;         // leftover samples from a split vorbis frame
  int ogg_channels = 0;
  bool ogg_eof = false;

  bool eof = false;

  ~Impl() {
    if (mp3_open) {
      drmp3_uninit(&mp3);
      mp3_open = false;
    }
    if (ogg) {
      stb_vorbis_close(ogg);
      ogg = nullptr;
    }
  }
};

// ---------------------------------------------------------------------------
// Special members (Impl is complete here, so these can be defaulted).
// ---------------------------------------------------------------------------
ChunkedReader::ChunkedReader() = default;
ChunkedReader::ChunkedReader(ChunkedReader&&) noexcept = default;
ChunkedReader& ChunkedReader::operator=(ChunkedReader&&) noexcept = default;
ChunkedReader::~ChunkedReader() = default;

// ---------------------------------------------------------------------------
// Factories: validate chunk_frames, sniff the content, dispatch.
// ---------------------------------------------------------------------------
StatusOr<ChunkedReader> ChunkedReader::open_file(const std::string& filename, int chunk_frames) {
  if (chunk_frames < 1 || chunk_frames > kMaxChunkFrames) {
    return Status::error(StatusCode::InvalidArg,
                         "stream: chunk_frames must be in [1, " + std::to_string(kMaxChunkFrames) +
                             "]");
  }
  std::uint8_t probe[kProbeBytes];
  std::size_t probe_len = 0;
  {
    std::ifstream f(filename, std::ios::binary);
    if (!f) {
      return Status::error(StatusCode::IoError, "stream: cannot open " + filename);
    }
    probe_len = static_cast<std::size_t>(
        f.read(reinterpret_cast<char*>(probe), static_cast<std::streamsize>(kProbeBytes)).gcount());
  }
  const FileFormat fmt = sniff_format(probe, probe_len);

  ChunkedReader reader;
  reader.impl_ = std::make_unique<Impl>();
  reader.impl_->chunk_frames = chunk_frames;

  Status st;
  switch (fmt) {
    case FileFormat::kWav:
      reader.impl_->kind = Impl::Kind::kWav;
      st = open_wav_file(*reader.impl_, filename);
      break;
    case FileFormat::kMp3:
      reader.impl_->kind = Impl::Kind::kMp3;
      st = open_mp3(*reader.impl_, filename);
      break;
    case FileFormat::kOggVorbis:
      reader.impl_->kind = Impl::Kind::kOgg;
      st = open_ogg(*reader.impl_, filename);
      break;
    case FileFormat::kAiff:
    case FileFormat::kFlac:
    case FileFormat::kOpus:
      st = Status::error(StatusCode::NotImplemented,
                         "stream: ChunkedReader supports WAV/MP3/OGG only");
      break;
    case FileFormat::kUnknown:
    default:
      st = Status::error(StatusCode::IoError, "stream: unrecognized format");
      break;
  }
  if (!st.ok()) {
    reader.impl_.reset();
    return st;
  }
  reader.format_.sample_rate = reader.impl_->sample_rate;
  reader.format_.num_channels = reader.impl_->num_channels;
  return reader;
}

StatusOr<ChunkedReader> ChunkedReader::open_memory(const std::uint8_t* data, std::size_t size,
                                                  int chunk_frames) {
  if (chunk_frames < 1 || chunk_frames > kMaxChunkFrames) {
    return Status::error(StatusCode::InvalidArg,
                         "stream: chunk_frames must be in [1, " + std::to_string(kMaxChunkFrames) +
                             "]");
  }
  if (data == nullptr || size == 0) {
    return Status::error(StatusCode::InvalidArg, "stream: empty or null input");
  }
  const FileFormat fmt = sniff_format(data, size);

  ChunkedReader reader;
  reader.impl_ = std::make_unique<Impl>();
  reader.impl_->chunk_frames = chunk_frames;
  reader.impl_->mem = data;
  reader.impl_->mem_size = size;

  Status st;
  switch (fmt) {
    case FileFormat::kWav:
      reader.impl_->kind = Impl::Kind::kWav;
      st = open_wav_mem(*reader.impl_, data, size);
      break;
    case FileFormat::kMp3:
      reader.impl_->kind = Impl::Kind::kMp3;
      st = open_mp3_mem(*reader.impl_, data, size);
      break;
    case FileFormat::kOggVorbis:
      reader.impl_->kind = Impl::Kind::kOgg;
      st = open_ogg_mem(*reader.impl_, data, size);
      break;
    case FileFormat::kAiff:
    case FileFormat::kFlac:
    case FileFormat::kOpus:
      st = Status::error(StatusCode::NotImplemented,
                         "stream: ChunkedReader supports WAV/MP3/OGG only");
      break;
    case FileFormat::kUnknown:
    default:
      st = Status::error(StatusCode::IoError, "stream: unrecognized format");
      break;
  }
  if (!st.ok()) {
    reader.impl_.reset();
    return st;
  }
  reader.format_.sample_rate = reader.impl_->sample_rate;
  reader.format_.num_channels = reader.impl_->num_channels;
  return reader;
}

// ---------------------------------------------------------------------------
// WAV open helpers.
// ---------------------------------------------------------------------------
// Streaming layout resolution: same field validation as wav_frame_layout but
// WITHOUT its whole-buffer semantics — no 1 GiB PCM cap (each chunk is bounded
// by chunk_frames, so allocation cannot run away; ADR cap semantics) and no
// int frame count (the total may exceed INT_MAX; every chunk is an int).
Status ChunkedReader::wav_finalize(Impl& d, const std::uint8_t* fmt_payload, std::uint32_t fmt_size,
                                   std::uint32_t data_size) {
  WavFormatInfo info{};
  if (Status st = parse_wav_fmt(fmt_payload, fmt_size, info); !st.ok()) {
    return st;
  }
  const int ch = static_cast<int>(info.fmt.num_channels);
  const int sr = static_cast<int>(info.fmt.sample_rate);
  if (ch <= 0 || sr <= 0) {
    return Status::error(StatusCode::IoError, "wav: bad format fields");
  }
  const int bps = info.fmt.bits_per_sample;
  if (bps != 8 && bps != 16 && bps != 24 && bps != 32) {
    return Status::error(StatusCode::IoError, "wav: unsupported bit depth");
  }
  const int frame_bytes = ch * (bps / 8);
  if (frame_bytes <= 0 || data_size % static_cast<std::uint32_t>(frame_bytes) != 0) {
    return Status::error(StatusCode::IoError, "wav: bad data size");
  }
  d.wav_code = info.code;
  d.wav_bps = bps;
  d.wav_frame_bytes = frame_bytes;
  d.sample_rate = sr;
  d.num_channels = ch;
  d.wav_frames_left =
      static_cast<std::uint64_t>(data_size) / static_cast<std::uint64_t>(frame_bytes);
  d.wav_scratch.resize(static_cast<std::size_t>(d.chunk_frames) *
                       static_cast<std::size_t>(frame_bytes));
  return Status::OK();
}

Status ChunkedReader::open_wav_file(Impl& d, const std::string& filename) {
  auto ifs = std::make_unique<std::ifstream>(filename, std::ios::binary);
  if (!*ifs) {
    return Status::error(StatusCode::IoError, "stream: cannot open " + filename);
  }
  ifs->seekg(0, std::ios::end);
  const std::uint64_t file_len = static_cast<std::uint64_t>(ifs->tellg());
  if (file_len == 0) {
    return Status::error(StatusCode::IoError, "stream: empty file");
  }
  ifs->seekg(0, std::ios::beg);

  RiffHeader riff{};
  if (!ifs->read(reinterpret_cast<char*>(&riff), sizeof(riff))) {
    return Status::error(StatusCode::IoError, "wav: too small");
  }
  if (!fourcc_eq(riff.riff, "RIFF") || !fourcc_eq(riff.wave, "WAVE")) {
    return Status::error(StatusCode::IoError, "wav: not RIFF/WAVE");
  }

  bool have_fmt = false;
  bool have_data = false;
  std::uint8_t fmt_payload[64];
  std::uint32_t fmt_size = 0;
  std::uint64_t data_off = 0;
  std::uint32_t data_size = 0;

  while (true) {
    ChunkHeader ch{};
    if (!ifs->read(reinterpret_cast<char*>(&ch), sizeof(ch))) {
      break;  // end of file (missing trailing pad byte is tolerated)
    }
    const std::uint64_t off = static_cast<std::uint64_t>(ifs->tellg());
    if (off + ch.size > file_len) {
      return Status::error(StatusCode::IoError, "wav: truncated chunk");
    }
    if (fourcc_eq(ch.id, "fmt ")) {
      const std::uint32_t n = std::min<std::uint32_t>(ch.size, sizeof(fmt_payload));
      if (!ifs->read(reinterpret_cast<char*>(fmt_payload), static_cast<std::streamsize>(n))) {
        return Status::error(StatusCode::IoError, "wav: truncated chunk");
      }
      fmt_size = n;
      have_fmt = true;
    } else if (fourcc_eq(ch.id, "data")) {
      data_off = off;
      data_size = ch.size;
      have_data = true;
    }
    ifs->seekg(static_cast<std::streamoff>(off + ch.size + (ch.size & 1u)));
  }

  if (!have_fmt || !have_data) {
    return Status::error(StatusCode::IoError, "wav: missing fmt/data");
  }
  if (Status st = wav_finalize(d, fmt_payload, fmt_size, data_size); !st.ok()) {
    return st;
  }
  ifs->clear();
  ifs->seekg(static_cast<std::streamoff>(data_off));
  d.from_file = true;
  d.file = std::move(ifs);
  return Status::OK();
}

Status ChunkedReader::open_wav_mem(Impl& d, const std::uint8_t* data, std::size_t size) {
  if (size < sizeof(RiffHeader) + sizeof(ChunkHeader) + sizeof(FmtChunk)) {
    return Status::error(StatusCode::IoError, "wav: too small");
  }
  const auto* riff = reinterpret_cast<const RiffHeader*>(data);
  if (!fourcc_eq(riff->riff, "RIFF") || !fourcc_eq(riff->wave, "WAVE")) {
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
    if (fourcc_eq(ch.id, "fmt ")) {
      fmt_payload = data + off;
      fmt_size = ch.size;
    } else if (fourcc_eq(ch.id, "data")) {
      pcm = data + off;
      pcm_size = ch.size;
    }
    off += ch.size + (ch.size & 1u);
  }
  if (fmt_payload == nullptr || pcm == nullptr) {
    return Status::error(StatusCode::IoError, "wav: missing fmt/data");
  }
  if (Status st = wav_finalize(d, fmt_payload, fmt_size, pcm_size); !st.ok()) {
    return st;
  }
  d.from_file = false;
  d.wav_mem_pcm = pcm;
  d.wav_mem_consumed = 0;
  return Status::OK();
}

// ---------------------------------------------------------------------------
// MP3 open helpers.
// ---------------------------------------------------------------------------
Status ChunkedReader::open_mp3(Impl& d, const std::string& filename) {
  if (!drmp3_init_file(&d.mp3, filename.c_str(), nullptr)) {
    return Status::error(StatusCode::IoError, "stream: cannot open or invalid mp3: " + filename);
  }
  d.mp3_open = true;
  const int sr = static_cast<int>(d.mp3.sampleRate);
  const int ch = static_cast<int>(d.mp3.channels);
  if (sr <= 0 || ch <= 0) {
    drmp3_uninit(&d.mp3);
    d.mp3_open = false;
    return Status::error(StatusCode::IoError, "stream: mp3: bad stream format");
  }
  d.mp3_claimed = drmp3_get_pcm_frame_count(&d.mp3);
  if (d.mp3_claimed == 0) {
    drmp3_uninit(&d.mp3);
    d.mp3_open = false;
    return Status::error(StatusCode::IoError, "stream: mp3: no audio frames");
  }
  d.sample_rate = sr;
  d.num_channels = ch;
  d.mp3_scratch.resize(static_cast<std::size_t>(d.chunk_frames) * static_cast<std::size_t>(ch));
  return Status::OK();
}

Status ChunkedReader::open_mp3_mem(Impl& d, const std::uint8_t* data, std::size_t size) {
  if (size > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) {
    return Status::error(StatusCode::InvalidArg, "stream: mp3: input too large");
  }
  if (!drmp3_init_memory(&d.mp3, data, size, nullptr)) {
    return Status::error(StatusCode::IoError, "stream: invalid mp3 data");
  }
  d.mp3_open = true;
  const int sr = static_cast<int>(d.mp3.sampleRate);
  const int ch = static_cast<int>(d.mp3.channels);
  if (sr <= 0 || ch <= 0) {
    drmp3_uninit(&d.mp3);
    d.mp3_open = false;
    return Status::error(StatusCode::IoError, "stream: mp3: bad stream format");
  }
  d.mp3_claimed = drmp3_get_pcm_frame_count(&d.mp3);
  if (d.mp3_claimed == 0) {
    drmp3_uninit(&d.mp3);
    d.mp3_open = false;
    return Status::error(StatusCode::IoError, "stream: mp3: no audio frames");
  }
  d.sample_rate = sr;
  d.num_channels = ch;
  d.mp3_scratch.resize(static_cast<std::size_t>(d.chunk_frames) * static_cast<std::size_t>(ch));
  return Status::OK();
}

// ---------------------------------------------------------------------------
// OGG open helpers.
// ---------------------------------------------------------------------------
Status ChunkedReader::ogg_init_state(Impl& d) {
  const stb_vorbis_info info = stb_vorbis_get_info(d.ogg);
  const int sr = static_cast<int>(info.sample_rate);
  const int ch = static_cast<int>(info.channels);
  if (sr <= 0 || ch <= 0) {
    stb_vorbis_close(d.ogg);
    d.ogg = nullptr;
    return Status::error(StatusCode::IoError, "stream: ogg: bad stream format");
  }
  d.sample_rate = sr;
  d.num_channels = ch;
  d.ogg_channels = ch;
  d.ogg_scratch.resize(static_cast<std::size_t>(d.chunk_frames) * static_cast<std::size_t>(ch));
  d.ogg_pending.clear();
  d.ogg_eof = false;
  return Status::OK();
}

Status ChunkedReader::open_ogg(Impl& d, const std::string& filename) {
  std::unique_ptr<char[]> setup_buf = make_stb_setup_buffer();
  if (!setup_buf) {
    return Status::error(StatusCode::OutOfMemory,
                         "stream: ogg: cannot allocate stb_vorbis setup buffer");
  }
  stb_vorbis_alloc alloc;
  alloc.alloc_buffer = setup_buf.get();
  alloc.alloc_buffer_length_in_bytes = kStbAllocBufferBytes;
  int err = 0;
  if (!stb_probe_setup_budget_filename(filename.c_str(), setup_buf.get())) {
    return stb_nearcap_rejection("stream: ");
  }
  stb_vorbis* handle = stb_vorbis_open_filename(filename.c_str(), &err, &alloc);
  if (handle == nullptr) {
    if (err == VORBIS_outofmem) {
      return Status::error(StatusCode::OutOfMemory,
                           "stream: ogg: stb_vorbis allocation exceeds " +
                               std::to_string(kStbAllocBufferBytes) + "-byte cap");
    }
    return Status::error(StatusCode::IoError,
                         "stream: ogg: invalid vorbis stream (stb_vorbis error " +
                             std::to_string(err) + ")");
  }
  d.ogg = handle;
  d.ogg_setup_buf = std::move(setup_buf);
  return ogg_init_state(d);
}

Status ChunkedReader::open_ogg_mem(Impl& d, const std::uint8_t* data, std::size_t size) {
  if (size > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
    return Status::error(StatusCode::InvalidArg, "stream: ogg: input too large");
  }
  std::unique_ptr<char[]> setup_buf = make_stb_setup_buffer();
  if (!setup_buf) {
    return Status::error(StatusCode::OutOfMemory,
                         "stream: ogg: cannot allocate stb_vorbis setup buffer");
  }
  stb_vorbis_alloc alloc;
  alloc.alloc_buffer = setup_buf.get();
  alloc.alloc_buffer_length_in_bytes = kStbAllocBufferBytes;
  int err = 0;
  if (!stb_probe_setup_budget_memory(data, size, setup_buf.get())) {
    return stb_nearcap_rejection("stream: ");
  }
  stb_vorbis* handle = stb_vorbis_open_memory(data, static_cast<int>(size), &err, &alloc);
  if (handle == nullptr) {
    if (err == VORBIS_outofmem) {
      return Status::error(StatusCode::OutOfMemory,
                           "stream: ogg: stb_vorbis allocation exceeds " +
                               std::to_string(kStbAllocBufferBytes) + "-byte cap");
    }
    return Status::error(StatusCode::IoError,
                         "stream: ogg: invalid vorbis stream (stb_vorbis error " +
                             std::to_string(err) + ")");
  }
  d.ogg = handle;
  d.ogg_setup_buf = std::move(setup_buf);
  return ogg_init_state(d);
}

// ---------------------------------------------------------------------------
// Pull implementations.
// ---------------------------------------------------------------------------
StatusOr<AudioBuffer> ChunkedReader::pull_wav(Impl& d) {
  if (d.wav_frames_left == 0) {
    d.eof = true;
    return AudioBuffer();
  }
  const std::uint64_t want =
      std::min<std::uint64_t>(static_cast<std::uint64_t>(d.chunk_frames), d.wav_frames_left);
  const std::size_t n_samples =
      static_cast<std::size_t>(want) * static_cast<std::size_t>(d.num_channels);
  AudioBuffer buf(static_cast<int>(want), format_);
  const std::size_t bytes =
      static_cast<std::size_t>(want) * static_cast<std::size_t>(d.wav_frame_bytes);
  if (d.from_file) {
    if (!d.file->read(reinterpret_cast<char*>(d.wav_scratch.data()),
                      static_cast<std::streamsize>(bytes))) {
      return Status::error(StatusCode::IoError, "wav: truncated data");
    }
    if (!decode_wav_pcm_samples(d.wav_code, d.wav_bps, d.wav_scratch.data(), n_samples, buf.data())) {
      return Status::error(StatusCode::IoError, "wav: unsupported format");
    }
  } else {
    if (!decode_wav_pcm_samples(d.wav_code, d.wav_bps, d.wav_mem_pcm + d.wav_mem_consumed,
                                n_samples, buf.data())) {
      return Status::error(StatusCode::IoError, "wav: unsupported format");
    }
    d.wav_mem_consumed += bytes;
  }
  d.wav_frames_left -= want;
  if (d.wav_frames_left == 0) {
    d.eof = true;
  }
  return buf;
}

StatusOr<AudioBuffer> ChunkedReader::pull_mp3(Impl& d) {
  if (d.mp3_delivered >= d.mp3_claimed) {
    d.eof = true;
    return AudioBuffer();
  }
  const std::uint64_t remaining = d.mp3_claimed - d.mp3_delivered;
  const std::uint64_t want =
      std::min<std::uint64_t>(static_cast<std::uint64_t>(d.chunk_frames), remaining);
  const std::uint64_t got =
      drmp3_read_pcm_frames_f32(&d.mp3, static_cast<drmp3_uint64>(want), d.mp3_scratch.data());
  if (got == 0) {
    if (d.mp3_open) {
      drmp3_uninit(&d.mp3);
      d.mp3_open = false;
    }
    if (d.mp3_delivered != d.mp3_claimed) {
      return Status::error(StatusCode::IoError, "mp3: truncated stream");
    }
    d.eof = true;
    return AudioBuffer();
  }
  AudioBuffer buf(static_cast<int>(got), format_);
  std::memcpy(buf.data(), d.mp3_scratch.data(),
              static_cast<std::size_t>(got) * static_cast<std::size_t>(d.num_channels) *
                  sizeof(float));
  d.mp3_delivered += got;
  if (d.mp3_delivered >= d.mp3_claimed) {
    d.eof = true;
    if (d.mp3_open) {
      drmp3_uninit(&d.mp3);
      d.mp3_open = false;
    }
  }
  return buf;
}

StatusOr<AudioBuffer> ChunkedReader::pull_ogg(Impl& d) {
  const int ch = d.ogg_channels;
  const std::size_t cap =
      static_cast<std::size_t>(d.chunk_frames) * static_cast<std::size_t>(ch);
  std::size_t out = 0;

  // ① Drain any samples left over from a previously split vorbis frame.
  if (!d.ogg_pending.empty()) {
    const std::size_t take = std::min(cap, d.ogg_pending.size());
    std::memcpy(d.ogg_scratch.data(), d.ogg_pending.data(), take * sizeof(float));
    d.ogg_pending.erase(d.ogg_pending.begin(),
                        d.ogg_pending.begin() + static_cast<std::ptrdiff_t>(take));
    out = take;
  }

  // ② Pull whole vorbis frames until the chunk is full or the stream ends.
  //    Vorbis frames (1152+ samples) do not align to arbitrary chunk sizes,
  //    so a frame that straddles the boundary is split: the fitting whole
  //    frames go into this chunk, the remainder is buffered for the next pull.
  while (out < cap && !d.ogg_eof) {
    int frame_channels = 0;
    float** outputs = nullptr;
    const int n = stb_vorbis_get_frame_float(d.ogg, &frame_channels, &outputs);
    if (n == 0) {
      d.ogg_eof = true;
      break;
    }
    if (frame_channels != ch) {
      stb_vorbis_close(d.ogg);
      d.ogg = nullptr;
      return Status::error(StatusCode::IoError, "ogg: channel count changed mid-stream");
    }
    const std::size_t add = static_cast<std::size_t>(n) * static_cast<std::size_t>(ch);
    if (out + add <= cap) {
      interleave_vorbis(outputs, ch, 0, n, d.ogg_scratch.data() + out);
      out += add;
    } else {
      const std::size_t fill = cap - out;
      const int full_frames = static_cast<int>(fill / static_cast<std::size_t>(ch));
      interleave_vorbis(outputs, ch, 0, full_frames, d.ogg_scratch.data() + out);
      out += static_cast<std::size_t>(full_frames) * static_cast<std::size_t>(ch);
      const int rem_frames = n - full_frames;
      d.ogg_pending.resize(static_cast<std::size_t>(rem_frames) * static_cast<std::size_t>(ch));
      interleave_vorbis(outputs, ch, full_frames, rem_frames, d.ogg_pending.data());
      break;
    }
  }

  if (out == 0) {
    // pending was empty and the decoder hit EOF — nothing left to deliver.
    d.eof = true;
    return AudioBuffer();
  }

  AudioBuffer buf(static_cast<int>(out / static_cast<std::size_t>(ch)), format_);
  std::memcpy(buf.data(), d.ogg_scratch.data(), out * sizeof(float));
  if (d.ogg_eof && d.ogg_pending.empty()) {
    d.eof = true;
  }
  return buf;
}

StatusOr<AudioBuffer> ChunkedReader::read_next() {
  if (!impl_) {
    return Status::error(StatusCode::IoError, "stream: reader not initialized");
  }
  if (impl_->eof) {
    return AudioBuffer();
  }
  switch (impl_->kind) {
    case Impl::Kind::kWav:
      return pull_wav(*impl_);
    case Impl::Kind::kMp3:
      return pull_mp3(*impl_);
    case Impl::Kind::kOgg:
      return pull_ogg(*impl_);
  }
  return Status::error(StatusCode::IoError, "stream: internal error: unknown reader kind");
}

}  // namespace audiocodecs
}  // namespace oa
