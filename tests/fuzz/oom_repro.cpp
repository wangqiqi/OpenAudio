// Resident OOM regression driver (SPRINT-010 TASK-353 + SPRINT-011 TASK-357).
//
// Pins the post-fix contract for the archived libFuzzer OOM artifacts:
//
//   mp3/regression_oom_xing.mp3 — 2390 crafted bytes (ID3v2.4 + MPEG frame
//     + Xing/Info-style tag) that drove drain_drmp3 to a 4.43 GB peak RSS
//     before the decode cap landed (CI run 52250692309 fuzz job; local
//     /usr/bin/time -v repro measured 4427008 KB). Rejected fast with
//     StatusCode::OutOfMemory naming the 1073741824-byte PCM cap.
//
//   ogg/regression_oom_comment.ogg — 2497 crafted bytes (OggS + vorbis
//     identification + a comment header claiming ~2 GB string lengths)
//     that drove stb_vorbis's malloc path to a 2.05 GB peak RSS: the
//     comment len field passed stb's weak check and its EOF-blind fill
//     loop touched every page (CI run 52260701299 fuzz job; stage probe
//     measured a single 2043.4 MB allocation, 2093824 KB peak). Rejected
//     with StatusCode::OutOfMemory naming the 67108864-byte stb setup
//     buffer cap, having touched zero bytes.
//
// Plain main on every toolchain (the fuzz_replay pattern); ctest name
// oa_test_oom_repro. The exit-gate VERIFY additionally runs this binary
// under /usr/bin/time -v and asserts peak RSS < 100 MB (plan.md
// SPRINT-011 VERIFY). Content integrity is pinned separately by
// tests/fuzz/corpus/SHA256SUMS (oa_test_fuzz_corpus_sha256).

#include <oa/audiocodecs/io.hpp>
#include <oa/core/core.hpp>

#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#ifndef OA_FUZZ_CORPUS_DIR
#define OA_FUZZ_CORPUS_DIR ""
#endif

namespace {

int g_failures = 0;
#define CHECK(cond)                                                                          \
  do {                                                                                       \
    if (!(cond)) {                                                                           \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #cond << std::endl;      \
      ++g_failures;                                                                          \
    }                                                                                        \
  } while (0)

struct OomCase {
  const char* rel_path;   // under the fuzz corpus root
  const char* hint_ext;   // decodeMemory extension hint
  const char* cap_needle; // cap value the rejection message must name
  long limit_ms;          // per-case rejection-time bound (see below)
};

const OomCase kOomCases[] = {
    {"mp3/regression_oom_xing.mp3", ".mp3", "1073741824", 1000},
    {"ogg/regression_oom_comment.ogg", ".ogg", "67108864", 1000},
    // Near-cap hostile header (FOLLOWUP-OGG-NEARCAP): 18 dummy codebooks
    // push setup consumption to ~58.7 MiB — past the probe budget, under
    // the cap. Pre-guard this stream opened and decoded (entering the
    // unchecked make_block_array NULL window); the probe rejects it.
    // The bound is looser here ON PURPOSE: the rejection still requires
    // parsing ~16 codebooks x 262144 entries (compute_codewords +
    // compute_sorted_huffman) before the probe budget exhausts — real
    // work, ~250 ms unsanitized and >1 s under ASan/MSan instrumentation
    // (CI runs 52724629036: both sanitizer legs tripped the old 1000 ms
    // bound). 10 s still catches order-of-magnitude regressions (the
    // pre-fix paths were ~1 s wall for a 2 GB overcommit).
    {"ogg/regression_nearcap_setup.ogg", ".ogg", "67108864", 10000},
};

}  // namespace

int main() {
  for (const OomCase& c : kOomCases) {
    const std::string path = std::string(OA_FUZZ_CORPUS_DIR) + "/" + c.rel_path;
    std::ifstream f(path, std::ios::binary);
    if (!f) {
      std::cerr << "FAIL: cannot open regression corpus file: " << path << std::endl;
      ++g_failures;
      continue;
    }
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                                            std::istreambuf_iterator<char>());

    const auto t0 = std::chrono::steady_clock::now();
    const auto r = oa::audiocodecs::decodeMemory(bytes.data(), bytes.size(), c.hint_ext);
    const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - t0).count();

    CHECK(!r.ok());
    if (!r.ok()) {
      CHECK(r.status().code() == oa::StatusCode::OutOfMemory);
      CHECK(r.status().message().find(c.cap_needle) != std::string::npos);
    }
    // The pre-fix paths spent ~1 s assembling the hostile allocations; a
    // cap rejection must be prompt (per-case bound, see kOomCases).
    CHECK(elapsed_ms < c.limit_ms);
  }

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "oa_test_oom_repro OK (" << std::size(kOomCases)
            << " OOM artifacts rejected)" << std::endl;
  return 0;
}
