#include <oa/features/features.hpp>

#include <cmath>
#include <iostream>

static int g_failures = 0;
#define CHECK(cond)                                                                          \
  do {                                                                                       \
    if (!(cond)) {                                                                           \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #cond << std::endl;      \
      ++g_failures;                                                                          \
    }                                                                                        \
  } while (0)

int main() {
  constexpr int sr = 16000;
  oa::AudioBuffer buf(sr / 2, oa::AudioFormat{sr, 1});
  for (int i = 0; i < buf.num_frames(); ++i) {
    buf.data()[i] = 0.3f * std::sin(2.f * 3.14159265f * 440.f * i / sr);
  }

  oa::features::MelOptions mel_opt;
  mel_opt.n_fft = 512;
  mel_opt.hop_length = 160;
  mel_opt.n_mels = 80;
  auto mel = oa::features::melSpectrogram(buf, mel_opt);
  CHECK(mel.ok());
  CHECK(mel->n_bins == 80);
  CHECK(mel->n_frames > 0);

  oa::features::MfccOptions mfcc_opt;
  mfcc_opt.mel = mel_opt;
  mfcc_opt.n_mfcc = 13;
  auto mf = oa::features::mfcc(buf, mfcc_opt);
  CHECK(mf.ok());
  CHECK(mf->n_bins == 13);
  CHECK(mf->n_frames == mel->n_frames);

  // melFromSpectrogram must reject n_bins that do not match n_fft/2+1.
  oa::Spectrogram bad = *mel;
  bad.n_fft = 512;
  bad.n_bins = 64;  // should be 257 for n_fft=512
  bad.data.assign(static_cast<std::size_t>(bad.n_frames) * bad.n_bins, 0.f);
  auto bad_mel = oa::features::melFromSpectrogram(bad, mel_opt);
  CHECK(!bad_mel.ok());

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_features OK\n";
  return 0;
}
