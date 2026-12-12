// Record one second from the default capture device, touch it up with
// makeup gain, and play it back. Skips cleanly when no device exists.
#include <oa/audioio/audioio.hpp>

#include <iostream>

int main() {
  oa::audioio::AudioCapture capture;
  if (auto st = capture.open(0, oa::AudioFormat{16000, 1}); !st.ok()) {
    std::cout << "capture unavailable: " << st.message() << "\n";
    return 0;
  }

  oa::AudioBuffer recorded(16000, oa::AudioFormat{16000, 1});
  if (auto st = capture.read(recorded, 16000); !st.ok()) {
    std::cerr << "capture read failed: " << st.message() << "\n";
    return 1;
  }
  capture.release();
  std::cout << "captured frames=" << recorded.num_frames() << "\n";

  // A touch of makeup gain so quiet microphones are audible.
  recorded.apply_gain(1.5f);

  oa::audioio::AudioPlayer player;
  if (auto st = player.open(recorded.format()); !st.ok()) {
    std::cout << "playback unavailable: " << st.message() << "\n";
    return 0;
  }
  if (auto st = player.write(recorded); !st.ok()) {
    std::cerr << "playback write failed: " << st.message() << "\n";
    return 1;
  }
  (void)player.drain();
  std::cout << "played back 1s\n";
  return 0;
}
