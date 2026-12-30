// TASK-239 (SPRINT-17): deterministic random-feed guardrail over the
// three parse surfaces — annotation JSON v2, Praat TextGrid, and
// audiocodecs WAV (decodeMemory + read). Contract under test (per
// docs/api-conventions.md): malformed input never crashes, never hangs
// (fixed-seed, bounded loops), and never throws across the API
// boundary — it reports through Status / StatusOr. Valid mutation bases
// are produced by the library's own writers (save_json /
// save_textgrid) plus a canonical PCM16 WAV builder, so truncation and
// byte flips start from genuinely well-formed inputs. No framework —
// mirrors the hand-rolled CHECK style of the neighboring tests.

#include <oa/annotation/formats/json.hpp>
#include <oa/annotation/formats/textgrid.hpp>
#include <oa/annotation/types.hpp>
#include <oa/audiocodecs/audiocodecs.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

static int g_failures = 0;

#define CHECK(cond)                                                                          \
  do {                                                                                       \
    if (!(cond)) {                                                                           \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #cond << std::endl;      \
      ++g_failures;                                                                          \
    }                                                                                        \
  } while (0)

namespace {

using oa::annotation::Document;
using oa::annotation::Interval;
using oa::annotation::Tier;
using oa::annotation::TierKind;

// Temp paths (cwd = the ctest working directory; overwritten freely).
const char* kJsonPath = "test_fuzz_parsers.json.tmp";
const char* kTextGridPath = "test_fuzz_parsers.textgrid.tmp";
const char* kWavPath = "test_fuzz_parsers.wav.tmp";

/// Runs `f` and fails when any exception escapes the library boundary;
/// malformed input must come back as Status / StatusOr, never as a
/// thrown exception (review FB-3/S-2 house style).
template <typename F>
void no_throw(const char* surface, F&& f) {
  try {
    f();
  } catch (const std::exception& e) {
    std::cerr << "FAIL exception escaped " << surface << ": " << e.what() << std::endl;
    ++g_failures;
  } catch (...) {
    std::cerr << "FAIL non-standard exception escaped " << surface << std::endl;
    ++g_failures;
  }
}

bool write_bytes(const char* path, const std::vector<std::uint8_t>& bytes) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f) return false;
  f.write(reinterpret_cast<const char*>(bytes.data()),
          static_cast<std::streamsize>(bytes.size()));
  return static_cast<bool>(f);
}

std::vector<std::uint8_t> read_file(const char* path) {
  std::ifstream f(path, std::ios::binary);
  return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(f),
                                   std::istreambuf_iterator<char>());
}

/// Feeds one candidate byte string to every surface. The loaders may
/// succeed or fail — the only contract is the absence of crashes,
/// hangs (bounded by construction) and escaping exceptions.
void feed_all(const std::vector<std::uint8_t>& bytes) {
  CHECK(write_bytes(kJsonPath, bytes));
  CHECK(write_bytes(kTextGridPath, bytes));
  CHECK(write_bytes(kWavPath, bytes));

  no_throw("load_json", [&] {
    Document doc;
    static_cast<void>(oa::annotation::load_json(kJsonPath, doc));
  });
  no_throw("load_textgrid", [&] {
    Document doc;
    static_cast<void>(oa::annotation::load_textgrid(kTextGridPath, doc));
  });
  no_throw("decodeMemory", [&] {
    auto buf = oa::audiocodecs::decodeMemory(bytes.data(), bytes.size());
    static_cast<void>(buf);
  });
  no_throw("wav read", [&] {
    auto buf = oa::audiocodecs::read(kWavPath);
    static_cast<void>(buf);
  });
}

/// JSON only: the recursive-descent parser must refuse pathological
/// nesting depth (the kMaxDepth guard) instead of overflowing the stack.
void feed_json_only(const std::string& text) {
  const std::vector<std::uint8_t> bytes(text.begin(), text.end());
  CHECK(write_bytes(kJsonPath, bytes));
  no_throw("load_json deep", [&] {
    Document doc;
    static_cast<void>(oa::annotation::load_json(kJsonPath, doc));
  });
}

/// Small valid document — serialized by the library itself so the
/// mutation bases are genuinely well-formed.
Document base_doc() {
  Document doc;
  doc.audio().path = "test.wav";
  doc.audio().sample_rate = 16000;
  doc.audio().duration_sec = 1.0;

  Tier words;
  words.name = "words";
  words.kind = TierKind::Transcription;
  doc.add_tier(words);
  Interval iv;
  iv.start = 0.1;
  iv.end = 0.5;
  iv.label = "hi";
  doc.add_interval("words", iv);

  Tier events;
  events.name = "events";
  events.kind = TierKind::Span;
  events.labels.labels = {"speech", "noise"};
  doc.add_tier(events);
  return doc;
}

/// Canonical 44-byte-header PCM16 mono WAV, 800 samples. Content is
/// irrelevant; the shape is what the mutation bases need.
std::vector<std::uint8_t> pcm16_wav_bytes() {
  std::vector<std::uint8_t> out;
  const std::uint16_t channels = 1;
  const std::uint32_t rate = 8000;
  const std::uint16_t bits = 16;
  const std::uint16_t block_align = static_cast<std::uint16_t>(channels * (bits / 8));
  const std::uint32_t byte_rate = rate * block_align;

  std::vector<std::uint8_t> pcm;
  for (int i = 0; i < 800; ++i) {
    const std::uint16_t s = (i / 9) % 2 ? 0x4000u : 0xC000u;
    pcm.push_back(static_cast<std::uint8_t>(s & 0xFF));
    pcm.push_back(static_cast<std::uint8_t>(s >> 8));
  }
  const std::uint32_t data_size = static_cast<std::uint32_t>(pcm.size());

  auto push_u16 = [&](std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFF));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
  };
  auto push_u32 = [&](std::uint32_t v) {
    for (int i = 0; i < 4; ++i) {
      out.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF));
    }
  };
  auto push_tag = [&](const char* t) { out.insert(out.end(), t, t + 4); };

  push_tag("RIFF");
  push_u32(36 + data_size);
  push_tag("WAVE");
  push_tag("fmt ");
  push_u32(16);  // PCM fmt chunk size
  push_u16(1);   // audio_format = PCM
  push_u16(channels);
  push_u32(rate);
  push_u32(byte_rate);
  push_u16(block_align);
  push_u16(bits);
  push_tag("data");
  push_u32(data_size);
  out.insert(out.end(), pcm.begin(), pcm.end());
  return out;
}

void feed_pure_random(std::mt19937& rng) {
  std::uniform_int_distribution<std::size_t> len_dist(0, 512);
  std::uniform_int_distribution<int> byte_dist(0, 255);
  for (int i = 0; i < 300; ++i) {
    std::vector<std::uint8_t> b(len_dist(rng));
    for (auto& x : b) {
      x = static_cast<std::uint8_t>(byte_dist(rng));
    }
    feed_all(b);
  }
}

/// Prefixes of each valid base at a 1..8 then doubling stride — walks
/// every early-exit path of the header/schema checks.
void feed_truncations(const std::vector<std::vector<std::uint8_t>>& bases) {
  for (const auto& base : bases) {
    std::size_t keep = 0;
    std::size_t step = 1;
    for (int k = 0; k < 24 && keep <= base.size(); ++k) {
      feed_all(std::vector<std::uint8_t>(base.begin(),
                                         base.begin() + static_cast<std::ptrdiff_t>(keep)));
      keep += step;
      step = step < 8 ? step + 1 : step * 2;
    }
  }
}

// GCC 15.2 libstdc++ false positive (FOLLOWUP-GCC15): with -O2 the inliner
// loses the allocation origin through std::vector<unsigned char>'s
// ctor/dtor and reports -Wfree-nonheap-object at bits/new_allocator.h:172
// ("called on pointer '<unknown>'"). Reproduced on conda gcc 15.2.0; the
// code is sound (the vector owns its buffer — same allocator allocated it).
// Suppressed locally around the feeding loops rather than globally, and
// gated to GCC >= 15 so other toolchains keep the warning enabled.
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 15
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wfree-nonheap-object"
#endif

void feed_flips(std::mt19937& rng, const std::vector<std::vector<std::uint8_t>>& bases) {
  std::uniform_int_distribution<std::size_t> base_pick(0, bases.size() - 1);
  std::uniform_int_distribution<int> flip_count(1, 8);
  for (int i = 0; i < 300; ++i) {
    std::vector<std::uint8_t> b = bases[base_pick(rng)];
    if (b.empty()) continue;
    const int flips = flip_count(rng);
    std::uniform_int_distribution<std::size_t> pos(0, b.size() - 1);
    for (int f = 0; f < flips; ++f) {
      const std::uint8_t bit = static_cast<std::uint8_t>(1u << (rng() % 8));
      b[pos(rng)] ^= bit;
    }
    feed_all(b);
  }
}
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 15
#pragma GCC diagnostic pop
#endif

void feed_deep_nesting() {
  for (int depth : {1, 2, 3, 5, 8, 16, 64, 256, 1024, 4096, 16384, 100000}) {
    const std::size_t d = static_cast<std::size_t>(depth);
    std::string arrays(d, '[');
    arrays.append(d, ']');
    feed_json_only(arrays);

    std::string objs;
    for (int i = 0; i < depth; ++i) objs += "{\"a\":";
    objs += "0";
    for (int i = 0; i < depth; ++i) objs += "}";
    feed_json_only(objs);
  }
}

}  // namespace

int main() {
  // Valid mutation bases, generated by the library's own writers.
  const Document doc = base_doc();
  CHECK(oa::annotation::save_json(kJsonPath, doc).ok());
  CHECK(oa::annotation::save_textgrid(kTextGridPath, doc).ok());

  std::vector<std::vector<std::uint8_t>> bases;
  bases.push_back(read_file(kJsonPath));
  bases.push_back(read_file(kTextGridPath));
  bases.push_back(pcm16_wav_bytes());
  for (const auto& b : bases) {
    CHECK(!b.empty());
  }
  // Sanity: the unmutated bases go through every surface cleanly (no
  // parse-success assertion here — only the boundary contract).
  feed_all(bases[0]);
  feed_all(bases[1]);
  feed_all(bases[2]);

  for (unsigned int seed : {0xC0FFEEDu, 12345u, 987654321u}) {
    std::mt19937 rng(seed);
    feed_pure_random(rng);
    feed_truncations(bases);
    feed_flips(rng, bases);
    feed_deep_nesting();
  }

  std::remove(kJsonPath);
  std::remove(kTextGridPath);
  std::remove(kWavPath);

  if (g_failures != 0) {
    std::cerr << g_failures << " failure(s)" << std::endl;
    return 1;
  }
  std::printf("test_fuzz_parsers OK\n");
  return 0;
}
