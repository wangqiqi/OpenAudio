#include <oa/audioio/audioio.hpp>

#include <chrono>
#include <cmath>
#include <iostream>
#include <thread>
#include <utility>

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

  // Move-assign over an open player must release the previous device cleanly.
  oa::audioio::AudioPlayer other;
  CHECK(other.open(buf.format()));
  other = std::move(player);
  CHECK(other.isOpened());
  CHECK(other.write(buf));
  CHECK(other.drain());
  other.release();
  CHECK(!other.isOpened());

  // Blocking convenience play.
  auto play_st = oa::audioio::play(buf, true);
  CHECK(play_st);

  // Non-blocking: must return promptly; detached thread owns playback.
  play_st = oa::audioio::play(buf, false);
  CHECK(play_st);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  // Capture: soft-skip when no recording device is available in CI/headless.
  // NOTE: the ALSA capture path has not been verified against real hardware.
  oa::audioio::AudioCapture capture;
  auto cst = capture.open(0, oa::AudioFormat{16000, 1});
  if (!cst) {
    std::cout << "capture SKIP (no recording device): " << cst.message() << "\n";
  } else {
    CHECK(capture.isOpened());
    oa::AudioBuffer captured(4000, oa::AudioFormat{16000, 1});
    auto rst = capture.read(captured, 4000);
    CHECK(rst.ok());
    CHECK(captured.num_frames() > 0 && captured.num_frames() <= 4000);
    bool in_range = true;
    for (int i = 0; i < captured.num_frames(); ++i) {
      if (captured.data()[i] < -1.05f || captured.data()[i] > 1.05f) {
        in_range = false;
      }
    }
    CHECK(in_range);
    capture.release();
    CHECK(!capture.isOpened());
    CHECK(!capture.read(captured, 100).ok());  // closed capture must error
  }

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_audioio OK\n";
  return 0;
}
