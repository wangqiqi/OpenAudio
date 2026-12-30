// Plain-main corpus replay driver (every toolchain — gcc/MSVC/Windows get
// this via BUILD_OA_TESTS + ctest, no sanitizer needed). It walks
// tests/fuzz/corpus/<surface>/ and feeds every file through the same feed
// functions the libFuzzer engine uses, so historical crash regressions and
// the seed corpus are shared regression coverage on all stacks.
//
// The corpus layout is fixed: corpus/<json|textgrid|wav|mp3|ogg|opus|flac|ctm|rttm>/<file>.

#include "fuzz_targets.h"

#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

struct Surface {
  const char* dir;
  void (*feed)(const std::uint8_t*, std::size_t);
};

const Surface kSurfaces[] = {
    {"wav", oa::fuzz::feed_wav},         {"mp3", oa::fuzz::feed_mp3},
    {"ogg", oa::fuzz::feed_ogg},         {"opus", oa::fuzz::feed_opus},
    {"flac", oa::fuzz::feed_flac},       {"json", oa::fuzz::feed_json},
    {"textgrid", oa::fuzz::feed_textgrid}, {"ctm", oa::fuzz::feed_ctm},
    {"rttm", oa::fuzz::feed_rttm},
};

}  // namespace

int main() {
  const fs::path root = OA_FUZZ_CORPUS_DIR;
  if (!fs::exists(root)) {
    std::cerr << "FAIL: corpus dir missing: " << root << std::endl;
    return 1;
  }

  std::size_t fed = 0;
  std::size_t exceptions = 0;
  for (const Surface& surface : kSurfaces) {
    const fs::path dir = root / surface.dir;
    if (!fs::exists(dir)) {
      std::cerr << "FAIL: missing corpus subdir: " << dir << std::endl;
      return 1;
    }
    for (const auto& entry : fs::directory_iterator(dir)) {
      if (!entry.is_regular_file() || entry.path().filename() == "SHA256SUMS") {
        continue;
      }
      std::vector<std::uint8_t> bytes;
      try {
        const auto size = static_cast<std::size_t>(entry.file_size());
        bytes.resize(size);
        std::FILE* f = std::fopen(entry.path().string().c_str(), "rb");
        if (f == nullptr) {
          std::cerr << "FAIL: cannot open " << entry.path() << std::endl;
          return 1;
        }
        const std::size_t n = std::fread(bytes.data(), 1, size, f);
        std::fclose(f);
        if (n != size) {
          std::cerr << "FAIL: short read " << entry.path() << std::endl;
          return 1;
        }
      } catch (const std::exception& e) {
        std::cerr << "FAIL: reading " << entry.path() << ": " << e.what()
                  << std::endl;
        return 1;
      }

      // The feed contract: no exception escapes, no crash. A swallowed
      // exception (giant allocation from a hostile length field) counts as
      // a proper rejection and is tallied, not fatal.
      const bool clean = oa::fuzz::feed_guard(
          [&] { surface.feed(bytes.data(), bytes.size()); });
      if (!clean) {
        ++exceptions;
        std::cout << "replay: " << surface.dir << "/" << entry.path().filename().string()
                  << " rejected via exception (giant alloc allowed)" << std::endl;
      }
      ++fed;
    }
  }

  std::cout << "fuzz_replay: " << fed << " corpus inputs fed, " << exceptions
            << " rejected via exception" << std::endl;
  std::cout << "oa_test_fuzz_replay OK" << std::endl;
  return 0;
}
