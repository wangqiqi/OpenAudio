#include <oa/audiocodecs/audiocodecs.hpp>

#include "common/sample_utils.hpp"

#include <cstdio>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
  oa::AudioBuffer audio;
  if (argc >= 2) {
    auto loaded = oa::audiocodecs::read(argv[1]);
    if (!loaded) {
      std::cerr << loaded.status().message() << "\n";
      return 1;
    }
    audio = std::move(*loaded);
    std::cout << "read " << argv[1] << " frames=" << audio.num_frames() << "\n";
  } else {
    audio = oa::samples::make_tone(16000, 0.2, 440.f);
    std::cout << "using synthetic tone\n";
  }

  const std::string out = "oa_sample_roundtrip.wav";
  auto st = oa::audiocodecs::write(out, audio);
  if (!st) {
    std::cerr << st.message() << "\n";
    return 1;
  }
  auto again = oa::audiocodecs::read(out);
  if (!again) {
    std::cerr << again.status().message() << "\n";
    return 1;
  }
  std::cout << "wrote/read " << out << " frames=" << again->num_frames() << "\n";
  std::remove(out.c_str());
  return 0;
}
