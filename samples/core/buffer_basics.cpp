#include <oa/core/core.hpp>

#include "common/sample_utils.hpp"

#include <iostream>

int main() {
  std::cout << "OpenAudio " << oa::version() << "\n";
  auto buf = oa::samples::make_tone(16000, 0.25, 440.f);
  std::cout << "tone frames=" << buf.num_frames() << " sr=" << buf.sample_rate()
            << " ch=" << buf.num_channels() << "\n";

  auto slice = buf.view(0, 160);
  slice.apply_gain(0.5f);
  auto copy = buf.clone();
  std::cout << "view frames=" << slice.num_frames() << " clone frames=" << copy.num_frames() << "\n";

  oa::Image img(64, 32, 3);
  img.fill(0, 128, 255);
  std::cout << "image " << img.width() << "x" << img.height() << "\n";
  return 0;
}
