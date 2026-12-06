#include <oa/audiocodecs/audiocodecs.hpp>
#include <oa/features/features.hpp>

#include "common/sample_utils.hpp"

#include <iostream>

int main(int argc, char** argv) {
  oa::AudioBuffer audio;
  if (argc >= 2) {
    auto loaded = oa::audiocodecs::read(argv[1]);
    if (!loaded) {
      std::cerr << "read failed: " << loaded.status().message() << "\n";
      return 1;
    }
    audio = std::move(*loaded);
  } else {
    audio = oa::samples::make_tone(16000, 1.0, 440.f);
    std::cout << "no file; synthetic 440Hz. usage: " << argv[0] << " <audio.wav>\n";
  }

  std::cout << "loaded " << audio.num_frames() << " frames @ " << audio.sample_rate() << " Hz\n";
  oa::features::MelOptions opt;
  auto mel = oa::features::melSpectrogram(audio, opt);
  if (!mel) {
    std::cerr << "mel failed: " << mel.status().message() << "\n";
    return 1;
  }
  std::cout << "mel shape: frames=" << mel->n_frames << " mels=" << mel->n_bins << "\n";
  return 0;
}
