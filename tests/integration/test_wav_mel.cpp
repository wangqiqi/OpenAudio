#include <oa/audiocodecs/audiocodecs.hpp>
#include <oa/features/features.hpp>

#include <iostream>
#include <string>

#ifndef OA_TESTDATA_DIR
#define OA_TESTDATA_DIR ""
#endif

int main() {
  if (OA_TESTDATA_DIR[0] == '\0') {
    std::cerr << "OA_TESTDATA_DIR not set\n";
    return 1;
  }
  const std::string path = std::string(OA_TESTDATA_DIR) + "/synthetic/tone_440_16k_mono.wav";
  auto audio = oa::audiocodecs::read(path);
  if (!audio) {
    std::cerr << "read failed: " << audio.status().message() << "\n";
    return 1;
  }
  oa::features::MelOptions opt;
  opt.n_mels = 40;
  auto mel = oa::features::melSpectrogram(*audio, opt);
  if (!mel) {
    std::cerr << "mel failed: " << mel.status().message() << "\n";
    return 1;
  }
  if (mel->n_bins != 40 || mel->n_frames <= 0) {
    std::cerr << "unexpected mel shape\n";
    return 1;
  }
  std::cout << "oa_itest_wav_mel OK frames=" << mel->n_frames << "\n";
  return 0;
}
