#include <oa/analysis/analysis.hpp>
#include <oa/audiocodecs/audiocodecs.hpp>

#include <iostream>
#include <string>

#ifndef OA_TESTDATA_DIR
#define OA_TESTDATA_DIR ""
#endif

int main() {
  const std::string path = std::string(OA_TESTDATA_DIR) + "/synthetic/tone_440_16k_mono.wav";
  auto audio = oa::audiocodecs::read(path);
  if (!audio) {
    std::cerr << "read failed: " << audio.status().message() << "\n";
    return 1;
  }

  auto vad = oa::analysis::vadEnergy(*audio);
  if (!vad || vad->speech.empty()) {
    std::cerr << "vad failed\n";
    return 1;
  }

  oa::analysis::PitchOptions popt;
  popt.fmin = 100.f;
  popt.fmax = 600.f;
  auto pitch = oa::analysis::pitchF0(*audio, popt);
  if (!pitch) {
    std::cerr << "pitch failed: " << pitch.status().message() << "\n";
    return 1;
  }

  int voiced = 0;
  for (float f0 : pitch->f0_hz) {
    if (f0 > 0.f) {
      ++voiced;
    }
  }
  if (voiced < 5) {
    std::cerr << "expected voiced frames on 440Hz tone\n";
    return 1;
  }
  std::cout << "oa_itest_wav_analysis OK voiced=" << voiced << "\n";
  return 0;
}
