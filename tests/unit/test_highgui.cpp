#include <oa/dsp/dsp.hpp>
#include <oa/features/features.hpp>
#include <oa/highgui/highgui.hpp>

#include <cmath>
#include <cstdio>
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
  oa::AudioBuffer buf(sr / 4, oa::AudioFormat{sr, 1});
  for (int i = 0; i < buf.num_frames(); ++i) {
    buf.data()[i] = 0.4f * std::sin(2.f * 3.14159265f * 440.f * i / sr);
  }

  auto wave = oa::highgui::renderWaveform(buf, oa::Size{320, 100});
  CHECK(wave.width() == 320);
  CHECK(wave.height() == 100);
  CHECK(!wave.empty());

  oa::features::MelOptions mel_opt;
  mel_opt.n_fft = 256;
  mel_opt.hop_length = 128;
  mel_opt.n_mels = 40;
  auto mel = oa::features::melSpectrogram(buf, mel_opt);
  CHECK(mel.ok());

  auto img = oa::highgui::renderMel(*mel, oa::Size{200, 80});
  CHECK(img.width() == 200);
  CHECK(img.height() == 80);

  const char* path = "oa_test_mel.ppm";
  auto st = oa::highgui::imwrite(path, img);
  CHECK(st.ok());
  std::remove(path);

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_highgui OK\n";
  return 0;
}
