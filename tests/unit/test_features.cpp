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

  // Reusable filterbank: the prebuilt path matches the MelOptions path.
  auto fb = oa::features::makeMelFilterbank(mel_opt.n_mels, mel_opt.n_fft, sr);
  CHECK(fb.ok());
  oa::dsp::StftOptions stft_opt;
  stft_opt.n_fft = mel_opt.n_fft;
  stft_opt.hop_length = mel_opt.hop_length;
  auto spec = oa::dsp::stft(buf, stft_opt);
  CHECK(spec.ok());
  auto mel_prebuilt = oa::features::melFromSpectrogram(*spec, *fb, mel_opt.power, mel_opt.log_mel);
  auto mel_opts = oa::features::melFromSpectrogram(*spec, mel_opt);
  CHECK(mel_prebuilt.ok());
  CHECK(mel_opts.ok());
  CHECK(mel_prebuilt->n_frames == mel_opts->n_frames);
  CHECK(mel_prebuilt->n_bins == mel_opts->n_bins);
  double fb_diff = 0.0;
  for (std::size_t i = 0; i < mel_prebuilt->data.size(); ++i) {
    fb_diff = std::max(fb_diff, static_cast<double>(std::fabs(mel_prebuilt->data[i] - mel_opts->data[i])));
  }
  CHECK(fb_diff <= 1e-9);

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_features OK\n";
  return 0;
}
