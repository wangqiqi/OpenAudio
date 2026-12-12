// Minimal downstream consumer: read a WAV, resample, print the mel shape.
#include <oa/audiocodecs/audiocodecs.hpp>
#include <oa/core/core.hpp>
#include <oa/dsp/dsp.hpp>
#include <oa/features/features.hpp>

#include <cstdio>

int main(int argc, char** argv) {
  const char* path = argc > 1 ? argv[1] : "speech.wav";
  auto wav = oa::audiocodecs::read(path);
  if (!wav.ok()) {
    std::printf("cannot read %s: %s\n", path, wav.status().message().c_str());
    return 1;
  }
  auto down = oa::dsp::resample(*wav, 8000);
  if (!down.ok()) {
    return 1;
  }
  auto mel = oa::features::melSpectrogram(*down);
  if (!mel.ok()) {
    return 1;
  }
  std::printf("%s: %d Hz %d ch -> 8000 Hz, mel %d frames x %d mels\n", path,
              wav->sample_rate(), wav->num_channels(), mel->n_frames, mel->n_bins);
  return 0;
}
