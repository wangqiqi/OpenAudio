// Resident OOM regression driver (SPRINT-010, TASK-353).
//
// Pins the post-fix contract for the archived libFuzzer OOM artifact
// tests/fuzz/corpus/mp3/regression_oom_xing.mp3 — 2390 crafted bytes
// (ID3v2.4 + MPEG frame + Xing/Info-style tag) that drove drain_drmp3 to a
// 4.43 GB peak RSS before the decode cap landed (CI run 52250692309 fuzz
// job; local /usr/bin/time -v repro measured 4427008 KB). The feed must
// now be rejected fast, with StatusCode::OutOfMemory naming the cap,
// instead of allocating gigabytes from a stream-claimed frame count.
//
// Plain main on every toolchain (the fuzz_replay pattern); ctest name
// oa_test_oom_repro. The exit-gate VERIFY additionally runs this binary
// under /usr/bin/time -v and asserts peak RSS < 1.5 GiB (plan.md
// SPRINT-010 VERIFY). Content integrity is pinned separately by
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

}  // namespace

int main() {
  const std::string path = std::string(OA_FUZZ_CORPUS_DIR) + "/mp3/regression_oom_xing.mp3";
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    std::cerr << "FAIL: cannot open regression corpus file: " << path << std::endl;
    return 1;
  }
  const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                                        std::istreambuf_iterator<char>());

  const auto t0 = std::chrono::steady_clock::now();
  const auto r = oa::audiocodecs::decodeMemory(bytes.data(), bytes.size(), ".mp3");
  const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::steady_clock::now() - t0).count();

  CHECK(!r.ok());
  if (!r.ok()) {
    CHECK(r.status().code() == oa::StatusCode::OutOfMemory);
    CHECK(r.status().message().find("1073741824") != std::string::npos);
  }
  // The pre-fix path spent ~1.3 s assembling the hostile allocation; a cap
  // rejection must be immediate.
  CHECK(elapsed_ms < 1000);

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "oa_test_oom_repro OK (rejected in " << elapsed_ms << " ms)" << std::endl;
  return 0;
}