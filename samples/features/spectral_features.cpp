// Spectral descriptors + ASR frontend helpers (linear fbank, dB scale,
// CMVN) computed over a real speech fixture.
#include <oa/audiocodecs/audiocodecs.hpp>
#include <oa/dsp/dsp.hpp>
#include <oa/features/features.hpp>

#include "common/sample_utils.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <utility>

namespace {

template <typename T>
T expect(oa::StatusOr<T> result, const char* what) {
  if (!result.ok()) {
    std::cerr << what << ": " << result.status().message() << "\n";
    std::exit(1);
  }
  return std::move(*result);
}

}  // namespace

int main(int argc, char** argv) {
  std::string path = oa::samples::default_testdata("speech/sample-speech-short.wav");
  if (argc >= 2) {
    path = argv[1];
  }
  auto wav = expect(oa::audiocodecs::read(path), "read");
  oa::dsp::StftOptions opt;
  auto spec = expect(oa::dsp::stft(wav, opt), "stft");
  const int mid = spec.n_frames / 2;

  auto centroid = expect(oa::features::spectral_centroid(spec), "centroid");
  auto bandwidth = expect(oa::features::spectral_bandwidth(spec), "bandwidth");
  auto rolloff = expect(oa::features::spectral_rolloff(spec, 0.85f), "rolloff");
  auto flatness = expect(oa::features::spectral_flatness(spec), "flatness");
  auto flux = expect(oa::features::spectral_flux(spec), "flux");
  std::cout << "mid frame: centroid=" << centroid[mid] << " Hz, bandwidth="
            << bandwidth[mid] << " Hz, rolloff=" << rolloff[mid] << " Hz, flatness="
            << flatness[mid] << ", flux=" << flux[mid] << "\n";

  // ASR-style front end: linear filterbank -> dB -> per-bin CMVN.
  auto fbank = expect(oa::features::fbankFromSpectrogram(spec, 40), "fbank");
  auto db = expect(oa::features::power_to_db(fbank), "power_to_db");
  auto norm = expect(oa::features::cmvn(db, true), "cmvn");

  double raw_mean = 0.0;
  for (int t = 0; t < db.n_frames; ++t) {
    raw_mean += db.at(t, 0);
  }
  raw_mean /= db.n_frames;
  double norm_mean = 0.0;
  for (int t = 0; t < norm.n_frames; ++t) {
    norm_mean += norm.at(t, 0);
  }
  norm_mean /= norm.n_frames;
  std::cout << "fbank bins=" << fbank.n_bins << "; CMVN bin0 mean " << raw_mean << " -> "
            << norm_mean << "\n";
  return 0;
}
