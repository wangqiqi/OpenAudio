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

  // Anti-aliased resampling quality (skip edge fade near the boundaries).
  {
    auto make_tone = [&](float freq, int frames) {
      oa::AudioBuffer t(frames, oa::AudioFormat{16000, 1});
      for (int i = 0; i < frames; ++i) {
        t.data()[i] = 0.5f * std::sin(2.f * 3.14159265f * freq * static_cast<float>(i) / 16000.f);
      }
      return t;
    };

    // 1) Downsampling keeps the tone: interior matches the ideal 8 kHz sine.
    auto down = oa::dsp::resample(make_tone(1000.f, 8000), 8000);
    CHECK(down.ok());
    CHECK(down->num_frames() == 4000);
    double max_err = 0.0;
    for (int i = 100; i < 3900; ++i) {
      const float ideal =
          0.5f * std::sin(2.f * 3.14159265f * 1000.f * static_cast<float>(i) / 8000.f);
      max_err = std::max(max_err, static_cast<double>(std::fabs(down->data()[i] - ideal)));
    }
    CHECK(max_err <= 2e-2);

    // 2) A tone far above the target Nyquist folds back attenuated (< -20 dB RMS).
    auto aliased = oa::dsp::resample(make_tone(7000.f, 8000), 8000);
    CHECK(aliased.ok());
    double energy = 0.0;
    const int n = aliased->num_frames();
    for (int i = 100; i < n - 100; ++i) {
      energy += static_cast<double>(aliased->data()[i]) * aliased->data()[i];
    }
    const double rms = std::sqrt(energy / std::max(1, n - 200));
    CHECK(rms <= 0.03);

    // 3) Upsampling keeps the tone as well.
    auto up = oa::dsp::resample(make_tone(1000.f, 4000), 32000);
    CHECK(up.ok());
    CHECK(up->num_frames() == 8000);
    double max_err_up = 0.0;
    for (int i = 200; i < 7800; ++i) {
      const float ideal =
          0.5f * std::sin(2.f * 3.14159265f * 1000.f * static_cast<float>(i) / 32000.f);
      max_err_up = std::max(max_err_up, static_cast<double>(std::fabs(up->data()[i] - ideal)));
    }
    CHECK(max_err_up <= 2e-2);
  }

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

  // Streaming STFT must match batch output bit-for-bit, including odd chunk
  // sizes and the no-center / short-window path.
  {
    auto stream = oa::dsp::StftStream::create(opt);
    CHECK(stream.ok());
    oa::Spectrogram acc;
    const int chunk_sizes[] = {1, 47, 3, 257, 16, 129};
    int fed = 0;
    int ci = 0;
    while (fed < buf.num_frames()) {
      const int n = std::min(chunk_sizes[ci % 6], buf.num_frames() - fed);
      CHECK(stream->push(buf.data() + fed, n, &acc));
      fed += n;
      ++ci;
    }
    CHECK(stream->flush(&acc));
    CHECK(acc.n_frames == spec->n_frames);
    CHECK(acc.data == spec->data);

    oa::dsp::StftOptions nopt;
    nopt.center = false;
    nopt.win_length = 400;
    nopt.window = oa::dsp::WindowType::Hamming;
    nopt.hop_length = 512;
    auto batch2 = oa::dsp::stft(buf, nopt);
    auto stream2 = oa::dsp::StftStream::create(nopt);
    CHECK(stream2.ok());
    oa::Spectrogram acc2;
    fed = 0;
    while (fed < buf.num_frames()) {
      const int n = std::min(101, buf.num_frames() - fed);
      CHECK(stream2->push(buf.data() + fed, n, &acc2));
      fed += n;
    }
    CHECK(stream2->flush(&acc2));
    CHECK(acc2.n_frames == batch2->n_frames);
    CHECK(acc2.data == batch2->data);
  }

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_dsp OK\n";
  return 0;
}
