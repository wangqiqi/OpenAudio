#pragma once

// Shared fuzzing feed functions for the OpenAudio parser surfaces
// (libFuzzer SPIKE, adopted plan B). One feed function per surface; the
// libFuzzer engine entries (tests/fuzz/fuzz_<surface>.cpp, clang only) and
// the plain-main replay driver (fuzz_replay.cpp, every toolchain) call the
// same functions so all stacks share one corpus and the historical crash
// regressions.
//
// Contract for every feed function: the input is untrusted bytes — the
// function must either return (Status rejection or successful parse) or be
// killed by the sanitizer; it must never let an exception escape and never
// crash the process on its own account. Anything else is a bug to file.

#include <oa/annotation/annotation.hpp>
#include <oa/annotation/formats/ctm.hpp>
#include <oa/annotation/formats/json.hpp>
#include <oa/annotation/formats/rttm.hpp>
#include <oa/annotation/formats/textgrid.hpp>
#include <oa/audiocodecs/io.hpp>
#include <oa/core/core.hpp>

#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>

namespace oa {
namespace fuzz {

/// One shared scratch file: annotation parsers read from a path, so the
/// in-memory fuzz bytes land here first. Single-threaded harnesses only.
constexpr const char* kScratchPath = "/tmp/oa_fuzz_input";

/// Run `fn`, swallow any escaping exception (a giant allocation from a
/// hostile length field is a rejection, not a harness crash). Returns false
/// when an exception was swallowed.
template <typename Fn>
bool feed_guard(Fn&& fn) {
  try {
    fn();
    return true;
  } catch (...) {  // NOLINT: the harness boundary — hostile inputs must not escape
    return false;
  }
}

/// Write the fuzz bytes to the shared scratch path.
inline bool write_scratch(const std::uint8_t* data, std::size_t size) {
  std::FILE* f = std::fopen(kScratchPath, "wb");
  if (f == nullptr) {
    return false;
  }
  const std::size_t n = std::fwrite(data, 1, size, f);
  std::fclose(f);
  return n == size;
}

/// WAV parse: decodeMemory exercises the full container sniff + frame
/// layout + PCM decode path in-memory (read() shares the same core).
inline void feed_wav(const std::uint8_t* data, std::size_t size) {
  feed_guard([&] {
    (void)oa::audiocodecs::decodeMemory(data, size, ".wav");
  });
}

/// MP3 decode (vendored dr_mp3, default build). decodeMemory sniffs the
/// container from magic bytes and routes to the MP3 decoder; the extension
/// hint keeps the dispatch deterministic for the harness.
inline void feed_mp3(const std::uint8_t* data, std::size_t size) {
  feed_guard([&] {
    (void)oa::audiocodecs::decodeMemory(data, size, ".mp3");
  });
}

/// Ogg Vorbis decode (vendored stb_vorbis, default build). Same in-memory
/// decode path as feed_wav, routed to the Ogg container decoder.
inline void feed_ogg(const std::uint8_t* data, std::size_t size) {
  feed_guard([&] {
    (void)oa::audiocodecs::decodeMemory(data, size, ".ogg");
  });
}

/// Opus decode (in-tree Ogg demux + libopus, behind WITH_OPUS). Without
/// WITH_OPUS the dispatch layer reports NotImplemented and the bytes are not
/// parsed, so the feed is safe to call unconditionally; with it, this exercises
/// the self-written Ogg-Opus demuxer (S-6).
inline void feed_opus(const std::uint8_t* data, std::size_t size) {
  feed_guard([&] {
    (void)oa::audiocodecs::decodeMemory(data, size, ".opus");
  });
}

/// FLAC decode (vendored libFLAC, behind WITH_FLAC). Same guard as feed_opus:
/// without WITH_FLAC the dispatch layer reports NotImplemented, so the feed is
/// safe to call unconditionally; with it, this exercises the memory decode
/// path — the surface of FOLLOWUP-FLAC-MEM, whose type confusion went
/// undetected partly because no fuzz surface covered .flac.
inline void feed_flac(const std::uint8_t* data, std::size_t size) {
  feed_guard([&] {
    (void)oa::audiocodecs::decodeMemory(data, size, ".flac");
  });
}

/// JSON v2 (and its legacy v1 compatibility branch, reached by content).
inline void feed_json(const std::uint8_t* data, std::size_t size) {
  feed_guard([&] {
    if (!write_scratch(data, size)) {
      return;
    }
    oa::annotation::Document doc;
    (void)oa::annotation::load_json(kScratchPath, doc);
  });
}

inline void feed_textgrid(const std::uint8_t* data, std::size_t size) {
  feed_guard([&] {
    if (!write_scratch(data, size)) {
      return;
    }
    oa::annotation::Document doc;
    (void)oa::annotation::load_textgrid(kScratchPath, doc);
  });
}

inline void feed_ctm(const std::uint8_t* data, std::size_t size) {
  feed_guard([&] {
    if (!write_scratch(data, size)) {
      return;
    }
    oa::annotation::Document doc;
    (void)oa::annotation::load_ctm(kScratchPath, doc);
  });
}

inline void feed_rttm(const std::uint8_t* data, std::size_t size) {
  feed_guard([&] {
    if (!write_scratch(data, size)) {
      return;
    }
    oa::annotation::Document doc;
    (void)oa::annotation::load_rttm(kScratchPath, doc);
  });
}

}  // namespace fuzz
}  // namespace oa
