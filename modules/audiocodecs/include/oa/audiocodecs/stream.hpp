// Pull-based chunked decoding for content that can exceed the whole-buffer
// 1 GiB PCM cap (SPRINT-013). Design and cap semantics are frozen in
// docs/decisions.md ("Chunked streaming decode — ChunkedReader pull API +
// frozen whole-buffer caps").
//
// Contract highlights:
// - read_next() returns at most chunk_frames frames per call; EOF = an OK
//   Status holding an empty AudioBuffer (no new StatusCode is introduced).
// - Malformed or truncated input rejects with IoError; this path never
//   reports OutOfMemory for decoded chunk data — chunks hold real decoded
//   data only, so allocation is bounded by the input (ADR: cap semantics
//   frozen). The OGG open path still applies the SPRINT-011 64 MB stb_vorbis
//   setup ceiling and reports OutOfMemory if a crafted header exceeds it.
// - open_memory keeps a non-owning pointer into `data`: the caller must
//   keep the buffer alive for the reader's lifetime (same contract as
//   stb_vorbis_open_memory).
// - Supported: WAV, MP3, OGG Vorbis. AIFF/FLAC/Opus report NotImplemented
//   (future candidates); unrecognized content reports IoError.

#pragma once

#include <oa/core/core.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace oa {
namespace audiocodecs {

class ChunkedReader {
 public:
  /// Default chunk target: ~0.19 s of stereo 44.1 kHz ≈ 64 KB per chunk.
  static constexpr int kDefaultChunkFrames = 8192;
  /// Caller-error bound on chunk_frames (≈ 64 MB per chunk at the 16-channel
  /// maximum, float32).
  static constexpr int kMaxChunkFrames = 1 << 20;

  /// Open a file for chunked decode. The format is sniffed from content
  /// (the extension is not consulted), same rule as decodeMemory.
  static StatusOr<ChunkedReader> open_file(const std::string& filename,
                                           int chunk_frames = kDefaultChunkFrames);

  /// Open an in-memory buffer for chunked decode. `data` must outlive the
  /// returned reader (non-owning).
  static StatusOr<ChunkedReader> open_memory(const std::uint8_t* data, std::size_t size,
                                             int chunk_frames = kDefaultChunkFrames);

  /// Empty reader (StatusOr<T> value-initialization requirement). read_next
  /// on an empty reader reports IoError; use the open_* factories. Defined
  /// out-of-line (Impl is complete only in stream.cpp) so no consumer TU
  /// instantiates the pimpl's deleter against an incomplete type.
  ChunkedReader();
  ChunkedReader(ChunkedReader&&) noexcept;
  ChunkedReader& operator=(ChunkedReader&&) noexcept;
  ChunkedReader(const ChunkedReader&) = delete;
  ChunkedReader& operator=(const ChunkedReader&) = delete;
  ~ChunkedReader();

  /// Pull the next chunk (≤ chunk_frames frames). EOF = ok() + empty buffer.
  StatusOr<AudioBuffer> read_next();

  /// Valid after a successful open.
  const AudioFormat& format() const { return format_; }

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  AudioFormat format_{};

  StatusOr<AudioBuffer> pull_wav(Impl&);
  StatusOr<AudioBuffer> pull_mp3(Impl&);
  StatusOr<AudioBuffer> pull_ogg(Impl&);

  static Status open_wav_file(Impl&, const std::string& filename);
  static Status open_wav_mem(Impl&, const std::uint8_t* data, std::size_t size);
  static Status open_mp3(Impl&, const std::string& filename);
  static Status open_mp3_mem(Impl&, const std::uint8_t* data, std::size_t size);
  static Status open_ogg(Impl&, const std::string& filename);
  static Status open_ogg_mem(Impl&, const std::uint8_t* data, std::size_t size);
  static Status ogg_init_state(Impl&);
  static Status wav_finalize(Impl&, const std::uint8_t* fmt_payload, std::uint32_t fmt_size,
                             std::uint32_t data_size);
};

}  // namespace audiocodecs
}  // namespace oa
