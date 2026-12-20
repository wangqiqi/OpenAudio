// Moonshine internals: tokenizer.bin reader (header form) and the
// single-segment transcript assembly. Decode-loop correctness is covered by
// the real-model suite (verify_real_models.py --suite moonshine).
#include "moonshine.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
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

// Builds a header-form tokenizer.bin: ids 0..N-1 with the byte payloads given.
std::vector<std::uint8_t> make_tokenizer(const std::vector<std::vector<std::uint8_t>>& toks) {
  std::vector<std::uint8_t> out{0xFF, 0xFF, 'B', 'T', 'O', 'K',
                                1,    // version
                                1,    // encoding: BPE
  };
  const std::uint32_t count = static_cast<std::uint32_t>(toks.size());
  for (int i = 0; i < 4; ++i) {
    out.push_back(static_cast<std::uint8_t>((count >> (8 * i)) & 0xFF));
  }
  const std::uint32_t unk = 0xFFFFFFFFu;
  for (int i = 0; i < 4; ++i) {
    out.push_back(static_cast<std::uint8_t>((unk >> (8 * i)) & 0xFF));
  }
  for (const auto& tok : toks) {
    const std::size_t n = tok.size();
    if (n == 0) {
      out.push_back(0);
    } else if (n < 128) {
      out.push_back(static_cast<std::uint8_t>(n));
    } else {
      out.push_back(static_cast<std::uint8_t>(128 + n / 128));
      out.push_back(static_cast<std::uint8_t>(n % 128));
    }
    out.insert(out.end(), tok.begin(), tok.end());
  }
  return out;
}

}  // namespace

int main() {
  const std::vector<std::uint8_t> tok_bytes = make_tokenizer({
      {},
      {0xE2, 0x96, 0x81, 'h', 'e', 'l'},  // id 1: "▁hel"
      {'l', 'o'},                         // id 2: "lo"
  });

  const std::string dir = "oa_test_moonshine_tok";
  std::filesystem::create_directories(dir);
  {
    std::ofstream ofs(dir + "/tokenizer.bin", std::ios::binary);
    ofs.write(reinterpret_cast<const char*>(tok_bytes.data()),
              static_cast<std::streamsize>(tok_bytes.size()));
  }

  oa::asr::MoonshineTokenizer tok;
  CHECK(tok.load(dir + "/tokenizer.bin").ok());
  CHECK(tok.decode({1, 2}) == " hello");  // "▁hel" + "lo", marker becomes space
  CHECK(tok.decode({}).empty());
  CHECK(tok.decode({99}).empty());  // out-of-range ids contribute nothing

  // Malformed: truncated two-byte length → load error.
  {
    std::vector<std::uint8_t> bad = make_tokenizer({{}});
    bad.push_back(200);  // two-byte length marker without the second byte
    std::ofstream ofs(dir + "/tokenizer.bin", std::ios::binary);
    ofs.write(reinterpret_cast<const char*>(bad.data()),
              static_cast<std::streamsize>(bad.size()));
    CHECK(!tok.load(dir + "/tokenizer.bin").ok());
  }
  // Missing file → load error.
  CHECK(!tok.load(dir + "/nope.bin").ok());
  std::filesystem::remove_all(dir);

  // Transcript assembly: single full-clip segment, words proportioned.
  {
    auto t = oa::asr::moonshine_make_transcript(" hello world ", 2.0);
    CHECK(t.segments.size() == 1);
    CHECK(t.segments[0].text == "hello world");
    CHECK(t.segments[0].start == 0.0);
    CHECK(t.segments[0].end == 2.0);
    CHECK(t.words.size() == 2);
    CHECK(t.words[0].text == "hello");
    CHECK(t.words[1].text == "world");
    CHECK(t.words[0].start == 0.0);
    CHECK(t.words[0].end == t.words[1].start);
    CHECK(t.words[1].end == 2.0);
  }

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_moonshine OK\n";
  return 0;
}
