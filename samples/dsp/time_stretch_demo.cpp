// Time stretch and pitch shift (WSOLA): the same voice at another tempo or
// in another key. Writes slowed, sped-up and pitch-shifted copies next to
// the binary for listening and checks that tempo leaves the pitch alone.
#include <oa/analysis/analysis.hpp>
#include <oa/audiocodecs/audiocodecs.hpp>
#include <oa/dsp/dsp.hpp>

#include "common/sample_utils.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace {

template <typename T>
T expect(oa::StatusOr<T> result, const char* what) {
  if (!result.ok()) {
    std::cerr << what << ": " << result.status().message() << "\n";
    std::exit(1);
  }
  return std::move(*result);
}

// Median voiced F0 in Hz (0 when nothing is voiced). Uses 128 ms frames:
// this speaker's F0 sits near 100 Hz, and the long window keeps the track
// steady where a 40 ms window lets occasional octave slips through — which
// would hide what the stretch itself does to the pitch.
float median_f0(const oa::AudioBuffer& audio) {
  oa::analysis::PitchOptions opt;
  opt.frame_length = 2048;
  opt.hop_length = 512;
  opt.fmin = 60.f;
  opt.fmax = 500.f;
  const auto pitch = expect(oa::analysis::pitchF0(audio, opt), "pitchF0");
  std::vector<float> voiced;
  for (float f0 : pitch.f0_hz) {
    if (f0 > 0.f) {
      voiced.push_back(f0);
    }
  }
  if (voiced.empty()) {
    return 0.f;
  }
  std::nth_element(voiced.begin(), voiced.begin() + voiced.size() / 2, voiced.end());
  return voiced[voiced.size() / 2];
}

void save(const oa::AudioBuffer& audio, const char* argv0, const char* name) {
  const std::string path = oa::samples::beside_exe(argv0, name);
  if (auto st = oa::audiocodecs::write(path, audio); !st.ok()) {
    std::cerr << "write " << path << ": " << st.message() << "\n";
    std::exit(1);
  }
  std::cout << "  wrote " << path << "\n";
}

}  // namespace

int main(int argc, char** argv) {
  using namespace oa;

  std::string path = samples::default_testdata("speech/sample-speech-short.wav");
  if (argc >= 2) {
    path = argv[1];
  }
  auto loaded = expect(audiocodecs::read(path), "read");
  const int frames = std::min(loaded.num_frames(), 3 * loaded.sample_rate());
  const AudioBuffer audio = loaded.view(0, frames);
  const float seconds = static_cast<float>(frames) / loaded.sample_rate();
  std::cout << "audio: " << seconds << " s @ " << loaded.sample_rate() << " Hz, median F0 "
            << median_f0(audio) << " Hz\n";

  // Tempo: the duration scales by 1/rate, the pitch must not move.
  for (const double rate : {0.75, 1.5}) {
    const auto stretched = expect(dsp::time_stretch(audio, rate), "time_stretch");
    std::cout << "rate " << rate << ": " << seconds << " s -> "
              << static_cast<float>(stretched.num_frames()) / stretched.sample_rate()
              << " s, median F0 " << median_f0(stretched) << " Hz\n";
    save(stretched, argv[0],
         rate < 1.0 ? "oa_stretch_slower.wav" : "oa_stretch_faster.wav");
  }

  // Key: the duration stays, the pitch moves by the interval.
  for (const double semitones : {3.0, -4.0}) {
    const auto shifted = expect(dsp::pitch_shift(audio, semitones), "pitch_shift");
    std::cout << "pitch " << semitones << " semitones: median F0 " << median_f0(audio)
              << " -> " << median_f0(shifted) << " Hz (expected "
              << median_f0(audio) * std::pow(2.0, semitones / 12.0) << " Hz), "
              << static_cast<float>(shifted.num_frames()) / shifted.sample_rate() << " s\n";
    save(shifted, argv[0],
         semitones > 0.0 ? "oa_pitch_up3.wav" : "oa_pitch_down4.wav");
  }

  // Stereo input keeps its channel count and layout.
  AudioBuffer stereo(audio.num_frames(), AudioFormat{audio.sample_rate(), 2});
  for (int i = 0; i < audio.num_frames(); ++i) {
    stereo.data()[2 * i] = audio.data()[i];
    stereo.data()[2 * i + 1] = audio.data()[i];
  }
  const auto wide = expect(dsp::time_stretch(stereo, 1.25), "time_stretch");
  std::cout << "stereo input: " << wide.num_channels() << " channels, "
            << wide.num_frames() << " frames\n";
  return 0;
}
