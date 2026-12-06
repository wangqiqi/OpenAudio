#include <oa/audiocodecs/audiocodecs.hpp>
#include <oa/features/features.hpp>

#include <cmath>
#include <iostream>

int main(int argc, char** argv) {
  if (argc < 2) {
    // Synthesize a short tone if no file given
    oa::AudioBuffer buf(16000, oa::AudioFormat{16000, 1});
    for (int i = 0; i < buf.num_frames(); ++i) {
      buf.data()[i] = 0.2f * std::sin(2.f * 3.14159265f * 440.f * i / 16000.f);
    }
    oa::features::MelOptions opt;
    auto mel = oa::features::melSpectrogram(buf, opt);
    if (!mel) {
      std::cerr << "mel failed: " << mel.status().message() << "\n";
      return 1;
    }
    std::cout << "synthetic mel shape: frames=" << mel->n_frames << " mels=" << mel->n_bins << "\n";
    std::cout << "usage: " << argv[0] << " <audio.wav>\n";
    return 0;
  }

  auto audio = oa::audiocodecs::read(argv[1]);
  if (!audio) {
    std::cerr << "read failed: " << audio.status().message() << "\n";
    return 1;
  }
  std::cout << "loaded " << audio->num_frames() << " frames @ " << audio->sample_rate() << " Hz, "
            << audio->num_channels() << " ch\n";

  oa::features::MelOptions opt;
  auto mel = oa::features::melSpectrogram(*audio, opt);
  if (!mel) {
    std::cerr << "mel failed: " << mel.status().message() << "\n";
    return 1;
  }
  std::cout << "mel shape: frames=" << mel->n_frames << " mels=" << mel->n_bins << "\n";
  return 0;
}
