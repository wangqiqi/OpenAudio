#include <oa/dsp/dsp.hpp>

#include <cmath>
#include <iostream>
#include <vector>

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
  oa::AudioBuffer buf(sr, oa::AudioFormat{sr, 1});
  // 440 Hz tone
  for (int i = 0; i < buf.num_frames(); ++i) {
    buf.data()[i] = 0.5f * std::sin(2.f * 3.14159265f * 440.f * static_cast<float>(i) / sr);
  }

  auto rs = oa::dsp::resample(buf, 8000);
  CHECK(rs.ok());
  CHECK(rs->sample_rate() == 8000);
  CHECK(rs->num_frames() > 0);

  oa::dsp::StftOptions opt;
  opt.n_fft = 512;
  opt.hop_length = 256;
  auto spec = oa::dsp::stft(buf, opt);
  CHECK(spec.ok());
  CHECK(spec->n_bins == 257);
  CHECK(spec->n_frames > 0);

  // Peak bin near 440 Hz: bin = freq * n_fft / sr
  const int expect_bin = static_cast<int>(std::lround(440.0 * opt.n_fft / sr));
  int peak_bin = 0;
  float peak = -1.f;
  const int mid = spec->n_frames / 2;
  for (int b = 0; b < spec->n_bins; ++b) {
    const float v = spec->at(mid, b);
    if (v > peak) {
      peak = v;
      peak_bin = b;
    }
  }
  CHECK(std::abs(peak_bin - expect_bin) <= 2);

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_dsp OK\n";
  return 0;
}
