#include <oa/features/features.hpp>

#include <cmath>
#include <cstdlib>
#include <iostream>

namespace {
#if defined(_WIN32)
void set_simd_env(const char* value) { _putenv_s("OA_DISABLE_SIMD", value); }
#else
void set_simd_env(const char* value) { setenv("OA_DISABLE_SIMD", value, 1); }
#endif
}  // namespace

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

  // Spectral descriptors on the 440 Hz tone.
  {
    oa::dsp::StftOptions sopt;
    auto spec = oa::dsp::stft(buf, sopt);
    CHECK(spec.ok());
    const int mid = spec->n_frames / 2;

    auto centroid = oa::features::spectral_centroid(*spec);
    CHECK(centroid.ok());
    CHECK(std::fabs((*centroid)[mid] - 440.f) < 30.f);

    auto bandwidth = oa::features::spectral_bandwidth(*spec);
    CHECK(bandwidth.ok());
    CHECK((*bandwidth)[mid] >= 0.f);

    auto rolloff = oa::features::spectral_rolloff(*spec, 0.99f);
    CHECK(rolloff.ok());
    CHECK((*rolloff)[mid] > (*centroid)[mid]);
    CHECK(!oa::features::spectral_rolloff(*spec, 1.5f).ok());

    auto flatness = oa::features::spectral_flatness(*spec);
    CHECK(flatness.ok());
    CHECK((*flatness)[mid] < 0.5f);  // pure tone is far from noise-like

    auto flux = oa::features::spectral_flux(*spec);
    CHECK(flux.ok());
    CHECK((*flux)[0] == 0.f);

    auto d = oa::features::delta(*mel, 2);
    CHECK(d.ok());
    CHECK(d->n_frames == mel->n_frames && d->n_bins == mel->n_bins);

    // ASR frontend helpers.
    auto fbank = oa::features::fbankFromSpectrogram(*spec, 40);
    CHECK(fbank.ok());
    CHECK(fbank->n_bins == 40 && fbank->n_frames == spec->n_frames);

    auto db = oa::features::power_to_db(*spec);
    CHECK(db.ok());
    double db_max = -1e30;
    double db_min = 1e30;
    for (float v : db->data) {
      db_max = std::max(db_max, static_cast<double>(v));
      db_min = std::min(db_min, static_cast<double>(v));
    }
    CHECK(db_max <= 0.f && db_min >= db_max - 80.1f);  // top_db clamp holds
    auto back_pow = oa::features::db_to_power(*db);
    CHECK(back_pow.ok());

    auto norm = oa::features::cmvn(*mel, true);
    CHECK(norm.ok());
    // Post-CMVN every bin has (approx) zero mean and unit variance.
    for (int k = 0; k < norm->n_bins; ++k) {
      double m = 0.0;
      for (int t = 0; t < norm->n_frames; ++t) m += norm->at(t, k);
      m /= norm->n_frames;
      CHECK(std::fabs(m) < 1e-3);
    }
  }

  // SIMD-vs-scalar consistency for mel apply: the AVX2 band dot reorders the
  // double accumulation, so results may differ by a few ulp from scalar.
  {
    set_simd_env("");
    auto mel_log = oa::features::melFromSpectrogram(*spec, *fb, true, true);
    auto mel_pow = oa::features::melFromSpectrogram(*spec, *fb, true, false);
    set_simd_env("1");
    auto mel_log_slow = oa::features::melFromSpectrogram(*spec, *fb, true, true);
    auto mel_pow_slow = oa::features::melFromSpectrogram(*spec, *fb, true, false);
    set_simd_env("");
    CHECK(mel_log.ok() && mel_pow.ok() && mel_log_slow.ok() && mel_pow_slow.ok());
    double worst = 0.0;
    for (std::size_t i = 0; i < mel_log->data.size(); ++i) {
      worst = std::max(worst, std::fabs(static_cast<double>(mel_log->data[i]) -
                                        static_cast<double>(mel_log_slow->data[i])) /
                                  std::max(1.0, std::fabs(static_cast<double>(mel_log_slow->data[i]))));
      worst = std::max(worst, std::fabs(static_cast<double>(mel_pow->data[i]) -
                                        static_cast<double>(mel_pow_slow->data[i])) /
                                  std::max(1.0, std::fabs(static_cast<double>(mel_pow_slow->data[i]))));
    }
    CHECK(worst < 1e-5);
  }

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_features OK\n";
  return 0;
}
