#include <oa/analysis/analysis.hpp>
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
    audio = oa::samples::make_tone(16000, 1.0, 180.f, 0.3f);
    std::cout << "no file given; using 1s 180Hz tone\n";
  }

  std::cout << "audio: " << audio.num_frames() << " frames @ " << audio.sample_rate() << " Hz\n";

  auto vad = oa::analysis::vadEnergy(audio);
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

  auto pitch = oa::analysis::pitchF0(audio);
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

  // Level statistics: blind SNR and the spans that stand out of the floor.
  auto snr = oa::analysis::estimateSnr(audio);
  if (!snr) {
    std::cerr << "snr failed: " << snr.status().message() << "\n";
    return 1;
  }
  std::cout << "SNR: " << snr->snr_db << " dB (signal " << snr->signal_db << " dBFS, noise "
            << snr->noise_db << " dBFS)\n";
  auto spans = oa::analysis::nonsilentSegments(audio);
  if (!spans) {
    std::cerr << "segmentation failed: " << spans.status().message() << "\n";
    return 1;
  }
  std::cout << "Non-silent spans: " << spans->size() << "\n";
  for (const auto& seg : *spans) {
    std::cout << "  span [" << seg.start_sec << ", " << seg.end_sec << "] s\n";
  }

  // Spectral VAD next to the energy gate: it also asks for a periodic
  // spectrum, so a loud but noise-like frame does not count as speech.
  auto svad = oa::analysis::vadSpectral(audio);
  if (!svad) {
    std::cerr << "spectral vad failed: " << svad.status().message() << "\n";
    return 1;
  }
  int spectral_n = 0;
  for (bool s : svad->speech) {
    spectral_n += s ? 1 : 0;
  }
  std::cout << "VAD (spectral): " << spectral_n << "/" << svad->speech.size()
            << " frames speech, noise floor " << svad->noise_db << " dB\n";
  for (const auto& seg : oa::analysis::speechSegments(*svad)) {
    std::cout << "  segment [" << seg.start_sec << ", " << seg.end_sec << "] s\n";
  }

  auto onsets = oa::analysis::detectOnsets(audio);
  if (!onsets) {
    std::cerr << "onsets failed: " << onsets.status().message() << "\n";
    return 1;
  }
  std::cout << "Onsets: " << onsets->size();
  for (std::size_t i = 0; i < onsets->size() && i < 8; ++i) {
    std::cout << (i == 0 ? " at " : ", ") << (*onsets)[i];
  }
  std::cout << (onsets->size() > 8 ? ", ... s\n" : " s\n");

  auto mel = oa::features::melSpectrogram(audio);
  if (mel) {
    std::cout << "Mel: frames=" << mel->n_frames << " bins=" << mel->n_bins << "\n";
  }
  return 0;
}
