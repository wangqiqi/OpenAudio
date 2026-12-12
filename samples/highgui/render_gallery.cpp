// Renders the README gallery: waveform / spectrogram / Mel PNGs from
// samples/testdata audio, written with the in-tree PNG writer.
//
//   render_gallery [output_dir]   (default: next to the binary)
#include <oa/audiocodecs/audiocodecs.hpp>
#include <oa/dsp/dsp.hpp>
#include <oa/features/features.hpp>
#include <oa/highgui/highgui.hpp>

#include "common/sample_utils.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

oa::AudioBuffer load_or_die(const std::string& path) {
  auto loaded = oa::audiocodecs::read(path);
  if (!loaded) {
    std::cerr << "read " << path << " failed: " << loaded.status().message() << "\n";
    std::exit(1);
  }
  return std::move(*loaded);
}

void write_png(const std::string& dir, const char* name, const oa::Image& img) {
  const std::string path = dir + "/" + name;
  auto st = oa::highgui::imwrite(path, img);
  if (!st) {
    std::cerr << "write " << path << " failed: " << st.message() << "\n";
    std::exit(1);
  }
  std::cout << "wrote " << path << "\n";
}

}  // namespace

int main(int argc, char** argv) {
  std::string out_dir = oa::samples::exe_dir(argv[0]);
  if (argc >= 2) out_dir = argv[1];

  const auto speech = load_or_die(oa::samples::default_testdata("speech/sample-speech-short.wav"));
  const auto music = load_or_die(oa::samples::default_testdata("music/goldberg_aria_10s.wav"));
  const auto chirp = load_or_die(oa::samples::default_testdata("synthetic/chirp_16k_mono.wav"));

  auto mel_speech = oa::features::melSpectrogram(speech);
  auto spec_music = oa::dsp::stft(music);
  auto spec_chirp = oa::dsp::stft(chirp);
  if (!mel_speech || !spec_music || !spec_chirp) {
    std::cerr << "spectrogram failed\n";
    return 1;
  }

  write_png(out_dir, "oa_waveform_speech.png",
            oa::highgui::renderWaveform(speech, oa::Size{800, 200}));
  write_png(out_dir, "oa_mel_speech.png",
            oa::highgui::renderMel(*mel_speech, oa::Size{800, 400}));
  write_png(out_dir, "oa_spectrogram_music.png",
            oa::highgui::renderSpectrogram(*spec_music, oa::Size{800, 400}));
  write_png(out_dir, "oa_spectrogram_chirp.png",
            oa::highgui::renderSpectrogram(*spec_chirp, oa::Size{800, 400}));
  return 0;
}
