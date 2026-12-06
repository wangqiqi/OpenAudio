#include <oa/audiocodecs/audiocodecs.hpp>
#include <oa/features/features.hpp>
#include <oa/highgui/highgui.hpp>

#include <cmath>
#include <iostream>
#include <string>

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
    audio = oa::AudioBuffer(16000, oa::AudioFormat{16000, 1});
    for (int i = 0; i < audio.num_frames(); ++i) {
      audio.data()[i] = 0.2f * std::sin(2.f * 3.14159265f * 440.f * i / 16000.f);
    }
    std::cout << "no file given; using 1s 440Hz tone\n";
  }

  oa::features::MelOptions opt;
  auto mel = oa::features::melSpectrogram(audio, opt);
  if (!mel) {
    std::cerr << "mel failed: " << mel.status().message() << "\n";
    return 1;
  }

  auto wave_img = oa::highgui::renderWaveform(audio, oa::Size{640, 160});
  auto mel_img = oa::highgui::renderMel(*mel, oa::Size{640, 360});
  oa::highgui::imwrite("oa_waveform.ppm", wave_img);
  oa::highgui::imwrite("oa_mel.ppm", mel_img);
  std::cout << "wrote oa_waveform.ppm and oa_mel.ppm (mel frames=" << mel->n_frames
            << " bins=" << mel->n_bins << ")\n";

  auto play_st = oa::highgui::play(audio, true);
  if (!play_st) {
    std::cout << "play skipped: " << play_st.message() << "\n";
  } else {
    std::cout << "playback done\n";
  }
  return 0;
}
