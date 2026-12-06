#include <oa/audioio/audioio.hpp>

#include <cmath>
#include <iostream>

static int g_failures = 0;
#define CHECK(cond)                                                                          \
  do {                                                                                       \
    if (!(cond)) {                                                                           \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #cond << std::endl;      \
      ++g_failures;                                                                          \
    }                                                                                        \
  } while (0)

int main() {
  oa::AudioBuffer buf(8000, oa::AudioFormat{16000, 1});
  for (int i = 0; i < buf.num_frames(); ++i) {
    buf.data()[i] = 0.05f * std::sin(2.f * 3.14159265f * 440.f * i / 16000.f);
  }

  // Device may be unavailable in CI/headless — treat open failure as soft skip.
  oa::audioio::AudioPlayer player;
  auto st = player.open(buf.format());
  if (!st) {
    std::cout << "test_audioio SKIP (no playback device): " << st.message() << "\n";
    return 0;
  }
  CHECK(player.isOpened());
  CHECK(player.write(buf));
  CHECK(player.drain());
  player.release();
  CHECK(!player.isOpened());

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_audioio OK\n";
  return 0;
}
