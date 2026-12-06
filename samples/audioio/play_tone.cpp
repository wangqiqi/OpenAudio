#include <oa/audioio/audioio.hpp>

#include "common/sample_utils.hpp"

#include <iostream>

int main() {
  auto tone = oa::samples::make_tone(16000, 0.4, 440.f, 0.15f);
  auto st = oa::audioio::play(tone, true);
  if (!st) {
    std::cout << "play skipped/failed: " << st.message() << "\n";
    return 0;  // soft success without a device
  }
  std::cout << "played 440Hz tone\n";
  return 0;
}
