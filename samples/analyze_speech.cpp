#include <oa/analysis/analysis.hpp>
#include <oa/audiocodecs/audiocodecs.hpp>
#include <oa/features/features.hpp>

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
    const int sr = 16000;
    audio = oa::AudioBuffer(sr, oa::AudioFormat{sr, 1});
    for (int i = 0; i < audio.num_frames(); ++i) {
      audio.data()[i] = 0.3f * std::sin(2.f * 3.14159265f * 180.f * i / sr);
    }
    std::cout << "no file given; using 1s 180Hz tone\n";
  }

  std::cout << "audio: " << audio.num_frames() << " frames @ " << audio.sample_rate() << " Hz\n";

  oa::analysis::VadOptions vopt;
  auto vad = oa::analysis::vadEnergy(audio, vopt);
  if (!vad) {
    std::cerr << "vad failed: " << vad.status().message() << "\n";
    return 1;
  }
  int speech_n = 0;
  for (bool s : vad->speech) {
    speech_n += s ? 1 : 0;
  }
  std::cout << "VAD: " << speech_n << "/" << vad->speech.size() << " frames speech\n";
  for (const auto& seg : oa::analysis::speechSegments(*vad)) {
    std::cout << "  segment [" << seg.start_sec << ", " << seg.end_sec << "] s\n";
  }

  oa::analysis::PitchOptions popt;
  auto pitch = oa::analysis::pitchF0(audio, popt);
  if (!pitch) {
    std::cerr << "pitch failed: " << pitch.status().message() << "\n";
    return 1;
  }
  double sum = 0.0;
  int count = 0;
  for (float f0 : pitch->f0_hz) {
    if (f0 > 0.f) {
      sum += f0;
      ++count;
    }
  }
  if (count > 0) {
    std::cout << "F0: voiced " << count << "/" << pitch->f0_hz.size()
              << " frames, mean=" << (sum / count) << " Hz\n";
  } else {
    std::cout << "F0: no voiced frames\n";
  }

  oa::features::MelOptions mel_opt;
  auto mel = oa::features::melSpectrogram(audio, mel_opt);
  if (mel) {
    std::cout << "Mel: frames=" << mel->n_frames << " bins=" << mel->n_bins << "\n";
  }
  return 0;
}
