// ChunkedReader streaming-decode test (SPRINT-013 TASK-361).
//
// Covers, per the frozen ADR (docs/decisions.md):
//  - numerical identity: streaming chunk-by-chunk yields exactly the same
//    samples as the whole-buffer read(), across chunk sizes {1, 7, 8192, exact,
//    exact+1000}, for BOTH open_file and open_memory (WAV / MP3 / OGG), plus a
//    stereo WAV (the mono fixtures do not exercise interleaved multi-channel);
//  - chunk-boundary contract: every chunk ≤ chunk_frames, EOF = ok + empty,
//    EOF is idempotent;
//  - hostile input: truncated WAV/MP3 reject, garbage rejects, out-of-range
//    (including negative) chunk_frames reject (InvalidArg), AIFF/FLAC/Opus
//    report NotImplemented, an uninitialized reader rejects;
//  - the >1 GiB proof: a real 60-minute stereo WAV (~635 MB on disk, ~1.27 GB
//    of float PCM) streams through ChunkedReader in constant memory, while the
//    whole-buffer read() rejects the same file on the frozen 1 GiB cap.

#include <oa/audiocodecs/io.hpp>
#include <oa/audiocodecs/stream.hpp>
#include <oa/core/core.hpp>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void report(bool cond, const char* what, int line) {
  if (!cond) {
    std::cerr << "FAIL @" << line << ": " << what << std::endl;
    ++g_failures;
  }
}
#define CHECK(cond) report((cond), #cond, __LINE__)

std::vector<std::uint8_t> read_file_bytes(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(f)),
                                   std::istreambuf_iterator<char>());
}

bool write_file_prefix(const std::string& dst, const std::vector<std::uint8_t>& src,
                       std::size_t n) {
  std::ofstream f(dst, std::ios::binary);
  if (!f) {
    return false;
  }
  const std::size_t take = std::min(n, src.size());
  f.write(reinterpret_cast<const char*>(src.data()), static_cast<std::streamsize>(take));
  return f.good();
}

// Defined below (shared by the stereo identity test and the >1 GiB proof).
void write_pcm_wav(const std::string& path, int n_frames, int ch, int sr);

// Cross-platform temp base. A literal "/tmp/..." does not exist on Windows (it
// resolves to <drive>:\tmp and the write silently fails — this broke
// oa_test_codec_stream in CI run 52695095408). std::filesystem::temp_directory_path
// yields /tmp on Linux/macOS and %TEMP% on Windows; sibling tests already use
// <filesystem>. The oa_stream_* names are unique, and each test std::remove's
// its file, so writing straight into the temp dir is safe.
std::string temp_path(const std::string& name) {
  return (std::filesystem::temp_directory_path() / name).string();
}

// ---------------------------------------------------------------------------
// Numerical identity + chunk-boundary contract.
// ---------------------------------------------------------------------------
// Stream an already-open reader to EOF and verify it reproduces the
// whole-buffer reference exactly (sample-for-sample), respecting the
// chunk-bound contract and the EOF-is-idempotent rule.
void stream_and_verify(oa::audiocodecs::ChunkedReader& reader, const oa::AudioBuffer& whole,
                       int cf) {
  const int exact = whole.num_frames();
  const int ch = whole.format().num_channels;
  CHECK(reader.format().sample_rate == whole.format().sample_rate);
  CHECK(reader.format().num_channels == ch);

  std::vector<float> all;
  all.reserve(whole.num_samples());
  int total = 0;
  bool saw_eof = false;
  bool read_error = false;
  while (true) {
    auto c = reader.read_next();
    if (!c.ok()) {
      read_error = true;
      break;
    }
    if (c->empty()) {
      saw_eof = true;
      break;
    }
    CHECK(c->num_frames() <= cf);  // chunk-bound contract
    CHECK(c->format().num_channels == ch);
    all.insert(all.end(), c->data(), c->data() + c->num_samples());
    total += c->num_frames();
    CHECK(total <= exact);
  }
  CHECK(!read_error);
  CHECK(saw_eof);
  CHECK(total == exact);
  CHECK(all.size() == static_cast<std::size_t>(exact) * static_cast<std::size_t>(ch));

  if (!read_error && all.size() == whole.num_samples()) {
    bool identical = true;
    for (std::size_t i = 0; i < all.size(); ++i) {
      if (all[i] != whole.data()[i]) {
        identical = false;
        break;
      }
    }
    CHECK(identical);
  }

  // EOF is idempotent: further reads keep returning ok + empty.
  auto again = reader.read_next();
  CHECK(again.ok());
  if (again.ok()) {
    CHECK(again->empty());
  }
}

// Chunk sizes to sweep for a given frame count: small, a middle value, the
// exact frame count (single chunk), and exact+1000 (one chunk + slack).
std::vector<int> equivalence_chunk_sizes(int exact) {
  std::vector<int> sizes = {1, 7, 8192};
  if (exact >= 1 && exact <= oa::audiocodecs::ChunkedReader::kMaxChunkFrames) {
    sizes.push_back(exact);
    sizes.push_back(exact + 1000);
  }
  return sizes;
}

void check_equivalence(const std::string& path) {
  const auto whole = oa::audiocodecs::read(path);
  CHECK(whole.ok());
  if (!whole.ok()) {
    std::cerr << "  (skip equivalence: cannot whole-buffer read " << path << ")" << std::endl;
    return;
  }
  CHECK(whole->num_frames() > 0);
  for (int cf : equivalence_chunk_sizes(whole->num_frames())) {
    if (cf < 1 || cf > oa::audiocodecs::ChunkedReader::kMaxChunkFrames) {
      continue;
    }
    auto reader = oa::audiocodecs::ChunkedReader::open_file(path, cf);
    CHECK(reader.ok());
    if (!reader.ok()) {
      continue;
    }
    stream_and_verify(*reader, *whole, cf);
  }
}

// open_memory happy-path coverage (review M1): the memory factories are a
// separate code path (memory RIFF walk, drmp3_init_memory, stb_vorbis_open_memory)
// that the file-based sweep above does not touch.
void check_equivalence_memory(const std::string& path) {
  const auto bytes = read_file_bytes(path);
  const auto whole = oa::audiocodecs::read(path);
  CHECK(whole.ok());
  if (!whole.ok() || bytes.empty()) {
    std::cerr << "  (skip memory equivalence: " << path << ")" << std::endl;
    return;
  }
  CHECK(whole->num_frames() > 0);
  for (int cf : equivalence_chunk_sizes(whole->num_frames())) {
    if (cf < 1 || cf > oa::audiocodecs::ChunkedReader::kMaxChunkFrames) {
      continue;
    }
    // `bytes` outlives every reader created in this scope — open_memory is
    // non-owning, so the caller must keep the buffer alive (documented contract).
    auto reader = oa::audiocodecs::ChunkedReader::open_memory(bytes.data(), bytes.size(), cf);
    CHECK(reader.ok());
    if (!reader.ok()) {
      continue;
    }
    stream_and_verify(*reader, *whole, cf);
  }
}

// ---------------------------------------------------------------------------
// Hostile input.
// ---------------------------------------------------------------------------
void test_chunk_bounds() {
  const auto ogg =
      read_file_bytes(std::string(OA_TESTDATA_DIR) + "/formats/tone_440_44100_mono.ogg");
  CHECK(ogg.size() > 100);
  const auto r0 = oa::audiocodecs::ChunkedReader::open_memory(ogg.data(), ogg.size(), 0);
  CHECK(!r0.ok());
  if (!r0.ok()) {
    CHECK(r0.status().code() == oa::StatusCode::InvalidArg);
  }
  const auto rneg =
      oa::audiocodecs::ChunkedReader::open_memory(ogg.data(), ogg.size(), -1);
  CHECK(!rneg.ok());
  if (!rneg.ok()) {
    CHECK(rneg.status().code() == oa::StatusCode::InvalidArg);
  }
  const auto rmax = oa::audiocodecs::ChunkedReader::open_memory(
      ogg.data(), ogg.size(), oa::audiocodecs::ChunkedReader::kMaxChunkFrames + 1);
  CHECK(!rmax.ok());
  if (!rmax.ok()) {
    CHECK(rmax.status().code() == oa::StatusCode::InvalidArg);
  }
}

void test_garbage() {
  const std::vector<std::uint8_t> garbage(64, 0xA5);
  const auto r =
      oa::audiocodecs::ChunkedReader::open_memory(garbage.data(), garbage.size(), 8192);
  CHECK(!r.ok());
  if (!r.ok()) {
    CHECK(r.status().code() == oa::StatusCode::IoError);
  }
}

void test_not_implemented() {
  const char* fixtures[] = {
      "/formats/tone_440_16k_mono.flac",
      "/formats/tone_440_44100_mono.opus",
      "/formats/tone_440_16k_mono_16.aiff",
  };
  for (const char* f : fixtures) {
    const auto r =
        oa::audiocodecs::ChunkedReader::open_file(std::string(OA_TESTDATA_DIR) + f, 8192);
    CHECK(!r.ok());
    if (!r.ok()) {
      CHECK(r.status().code() == oa::StatusCode::NotImplemented);
    }
  }
}

void test_empty_reader() {
  oa::audiocodecs::ChunkedReader r;
  const auto x = r.read_next();
  CHECK(!x.ok());
}

void test_truncated_wav() {
  const auto bytes =
      read_file_bytes(std::string(OA_TESTDATA_DIR) + "/speech/sample-speech-short.wav");
  CHECK(bytes.size() > 1000);
  const std::string tmp = temp_path("oa_stream_trunc.wav");
  // Keep ~60% of the file: this lands inside the data chunk, so the RIFF walk
  // must reject a truncated chunk (or miss data entirely) — never succeed.
  CHECK(write_file_prefix(tmp, bytes, bytes.size() * 6 / 10));
  const auto r = oa::audiocodecs::ChunkedReader::open_file(tmp, 8192);
  CHECK(!r.ok());
  std::remove(tmp.c_str());
}

void test_truncated_mp3() {
  const auto bytes =
      read_file_bytes(std::string(OA_TESTDATA_DIR) + "/formats/tone_440_44100_mono.mp3");
  CHECK(bytes.size() > 1000);
  const std::string tmp = temp_path("oa_stream_trunc.mp3");
  CHECK(write_file_prefix(tmp, bytes, bytes.size() * 6 / 10));
  auto r = oa::audiocodecs::ChunkedReader::open_file(tmp, 4096);
  // The header survives the chop, so open may succeed; the truncation must
  // surface during read (claimed frame count exceeds what is physically
  // present). Either way the reader must not silently succeed short.
  bool got_error = false;
  if (r.ok()) {
    while (true) {
      auto c = r->read_next();
      if (!c.ok()) {
        got_error = true;
        break;
      }
      if (c->empty()) {
        break;  // clean EOF would mean the truncation went undetected
      }
    }
  } else {
    got_error = true;
  }
  CHECK(got_error);
  std::remove(tmp.c_str());
}

// ---------------------------------------------------------------------------
// Stereo numerical identity (review M2). The mono fixtures above do not
// exercise the interleaved multi-channel path; this generates a stereo WAV
// and verifies streaming == whole-buffer with a chunk size that does not divide
// the frame count (partial final chunk). Stereo OGG identity is covered by
// check_equivalence on formats/tone_stereo_44100.ogg in main() — the fixture
// that unblocked it after the FOLLOWUP-OGG-STEREO whole-buffer defect was
// fixed (drain_stb_vorbis now interleaves per-channel like interleave_vorbis).
// Stereo MP3 identity remains uncovered: dr_mp3 has no in-tree encoder path
// and no stereo MP3 fixture; the dr_mp3 decode loop is channel-interleaved by
// construction (unlike stb's per-channel outputs), so the exposure differs.
// ---------------------------------------------------------------------------
void test_stereo_wav_identity() {
  const std::string path = temp_path("oa_stream_stereo.wav");
  write_pcm_wav(path, 5000, 2, 44100);

  const auto whole = oa::audiocodecs::read(path);
  CHECK(whole.ok());
  if (whole.ok()) {
    CHECK(whole->format().num_channels == 2);
    auto reader = oa::audiocodecs::ChunkedReader::open_file(path, 777);
    CHECK(reader.ok());
    if (reader.ok()) {
      stream_and_verify(*reader, *whole, 777);
    }
  }
  std::remove(path.c_str());
}

// ---------------------------------------------------------------------------
// >1 GiB proof: real 60-minute WAV streams in constant memory; whole-buffer
// read() rejects it on the frozen 1 GiB cap.
// ---------------------------------------------------------------------------
void put_u16(std::vector<std::uint8_t>& b, std::uint16_t v) {
  b.push_back(static_cast<std::uint8_t>(v & 0xFF));
  b.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
}
void put_u32(std::vector<std::uint8_t>& b, std::uint32_t v) {
  b.push_back(static_cast<std::uint8_t>(v & 0xFF));
  b.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
  b.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFF));
  b.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFF));
}
void put_fourcc(std::vector<std::uint8_t>& b, const char* s) {
  for (int i = 0; i < 4; ++i) {
    b.push_back(static_cast<std::uint8_t>(s[i]));
  }
}

// Write a canonical 44-byte PCM WAV header + a deterministic int16 test pattern
// ((i % 256) - 128), in 1 MiB blocks. Shared by the stereo identity test and
// the >1 GiB proof.
void write_pcm_wav(const std::string& path, int n_frames, int ch, int sr) {
  const std::uint64_t data_size =
      static_cast<std::uint64_t>(n_frames) * static_cast<std::uint64_t>(ch) * 2ull;
  std::ofstream f(path, std::ios::binary);
  CHECK(static_cast<bool>(f));  // fail loudly, not silently, if the temp dir is unwritable
  if (!f) {
    return;
  }
  std::vector<std::uint8_t> header;
  header.reserve(44);
  put_fourcc(header, "RIFF");
  put_u32(header, static_cast<std::uint32_t>(36u + data_size));
  put_fourcc(header, "WAVE");
  put_fourcc(header, "fmt ");
  put_u32(header, 16);
  put_u16(header, 1);  // PCM
  put_u16(header, static_cast<std::uint16_t>(ch));
  put_u32(header, static_cast<std::uint32_t>(sr));
  put_u32(header, static_cast<std::uint32_t>(sr * ch * 2));  // byte rate
  put_u16(header, static_cast<std::uint16_t>(ch * 2));       // block align
  put_u16(header, 16);                                       // bits per sample
  put_fourcc(header, "data");
  put_u32(header, static_cast<std::uint32_t>(data_size));
  f.write(reinterpret_cast<const char*>(header.data()),
          static_cast<std::streamsize>(header.size()));

  constexpr std::size_t kBlockSamples = 524288;  // 1 MiB of int16
  std::vector<std::int16_t> block(kBlockSamples);
  std::uint64_t sample_index = 0;
  const std::uint64_t total_samples =
      static_cast<std::uint64_t>(n_frames) * static_cast<std::uint64_t>(ch);
  while (sample_index < total_samples) {
    const std::size_t n = static_cast<std::size_t>(
        std::min<std::uint64_t>(kBlockSamples, total_samples - sample_index));
    for (std::size_t i = 0; i < n; ++i) {
      block[i] = static_cast<std::int16_t>((sample_index + i) % 256 - 128);
    }
    f.write(reinterpret_cast<const char*>(block.data()),
            static_cast<std::streamsize>(n * sizeof(std::int16_t)));
    sample_index += n;
  }
}

void test_big_file() {
  const std::string path = temp_path("oa_stream_bigtest.wav");
  const int n_frames = 158760000;  // 60 min @ 44.1 kHz
  const int ch = 2;
  const int sr = 44100;

  write_pcm_wav(path, n_frames, ch, sr);

  // Stream the whole thing: constant memory, exact frame count.
  {
    auto reader = oa::audiocodecs::ChunkedReader::open_file(path, 8192);
    CHECK(reader.ok());
    if (reader.ok()) {
      CHECK(reader->format().sample_rate == sr);
      CHECK(reader->format().num_channels == ch);
      long long total = 0;
      while (true) {
        auto c = reader->read_next();
        CHECK(c.ok());
        if (!c.ok()) {
          break;
        }
        if (c->empty()) {
          break;
        }
        total += c->num_frames();
      }
      CHECK(total == static_cast<long long>(n_frames));
    }
  }

  // The whole-buffer path must reject the same file on the frozen 1 GiB cap.
  {
    const auto whole = oa::audiocodecs::read(path);
    CHECK(!whole.ok());
    if (!whole.ok()) {
      CHECK(whole.status().code() == oa::StatusCode::OutOfMemory);
      CHECK(whole.status().message().find("1073741824") != std::string::npos);
    }
  }

  std::remove(path.c_str());
}

}  // namespace

int main() {
  const std::string td = OA_TESTDATA_DIR;

  // Numerical identity + chunk boundaries — file and memory factories
  // (WAV / MP3 / OGG).
  check_equivalence(td + "/speech/sample-speech-short.wav");
  check_equivalence_memory(td + "/speech/sample-speech-short.wav");
  check_equivalence(td + "/formats/tone_440_44100_mono.mp3");
  check_equivalence_memory(td + "/formats/tone_440_44100_mono.mp3");
  check_equivalence(td + "/formats/tone_440_44100_mono.ogg");
  check_equivalence_memory(td + "/formats/tone_440_44100_mono.ogg");
  // Stereo OGG (review M2 / FOLLOWUP-OGG-STEREO): the whole-buffer path used
  // to copy n*channels floats out of the per-channel outputs[0] buffer —
  // heap over-read plus planar-instead-of-interleaved output. The streaming
  // path (interleave_vorbis) was always correct, so this identity check pins
  // the two paths together on a real stereo fixture.
  check_equivalence(td + "/formats/tone_stereo_44100.ogg");
  check_equivalence_memory(td + "/formats/tone_stereo_44100.ogg");
  check_equivalence(td + "/formats/sample.ogg");
  check_equivalence_memory(td + "/formats/sample.ogg");

  test_chunk_bounds();
  test_garbage();
  test_not_implemented();
  test_empty_reader();
  test_truncated_wav();
  test_truncated_mp3();
  test_stereo_wav_identity();
  test_big_file();

  if (g_failures) {
    std::cerr << g_failures << " failure(s)" << std::endl;
    return 1;
  }
  std::cout << "oa_test_codec_stream OK" << std::endl;
  return 0;
}
