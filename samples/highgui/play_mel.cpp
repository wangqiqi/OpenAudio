#include <oa/audiocodecs/audiocodecs.hpp>
#include <oa/features/features.hpp>
#include <oa/highgui/highgui.hpp>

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
    std::cout << "no file given; using 1s 440Hz tone\n";
  }

  auto mel = oa::features::melSpectrogram(audio);
  if (!mel) {
    std::cerr << "mel failed: " << mel.status().message() << "\n";
    return 1;
  }

  auto wave_img = oa::highgui::renderWaveform(audio, oa::Size{640, 160});
  auto mel_img = oa::highgui::renderMel(*mel, oa::Size{640, 360});
  const std::string wave_path = oa::samples::beside_exe(argv[0], "oa_waveform.ppm");
  const std::string mel_path = oa::samples::beside_exe(argv[0], "oa_mel.ppm");
  const std::string mel_png = oa::samples::beside_exe(argv[0], "oa_mel.png");
  oa::highgui::imwrite(wave_path, wave_img);
  oa::highgui::imwrite(mel_path, mel_img);
  oa::highgui::imwrite(mel_png, mel_img);
  std::cout << "wrote " << wave_path << ", " << mel_path << " and " << mel_png
            << " (mel frames=" << mel->n_frames << " bins=" << mel->n_bins << ")\n";

  auto play_st = oa::highgui::play(audio, true);
  if (!play_st) {
    std::cout << "play skipped: " << play_st.message() << "\n";
  } else {
    std::cout << "playback done\n";
  }
  return 0;
}
