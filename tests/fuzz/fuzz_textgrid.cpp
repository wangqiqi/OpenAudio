// libFuzzer entry for the textgrid surface (BUILD_OA_FUZZ, clang only).
// The replay driver in fuzz_replay.cpp feeds the same feed function with
// the corpus, so every toolchain shares the regression set.
#include "fuzz_targets.h"

#include <cstdint>
#include <cstddef>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  oa::fuzz::feed_textgrid(data, size);
  return 0;
}
