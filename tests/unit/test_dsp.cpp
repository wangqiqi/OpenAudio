#include <oa/analysis/analysis.hpp>
#include <oa/dsp/dsp.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <vector>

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
  std::cout << "[dsp] resample OK\n";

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

  std::cout << "[dsp] stft OK\n";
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
  std::cout << "[dsp] stft_streaming OK\n";

  // Bluestein chirp-z regression: dft_magnitude() switches to the chirp-z path
  // for non-power-of-two sizes >= 128 (whisper's STFT uses n_fft=400). The
  // spectrum must match a direct reference (centered framing + Hamming window +
  // naive DFT). n_fft=512 (power of two, RealFft path) is checked with the same
  // reference to confirm the reference framing itself is correct.
  {
    constexpr double kPi = 3.14159265358979323846;
    const int n_samples = 16000;
    oa::AudioBuffer exc(n_samples, oa::AudioFormat{sr, 1});
    unsigned seed = 12345u;
    for (int i = 0; i < n_samples; ++i) {
      seed = seed * 1664525u + 1013904223u;
      const float noise = static_cast<float>((seed >> 8) / 8388608.0 - 1.0);
      exc.data()[i] = 0.6f * noise +
                      0.4f * std::sin(2.f * 3.14159265f * 997.f * static_cast<float>(i) / sr);
    }
    const std::vector<float> signal(exc.data(), exc.data() + n_samples);

    // Reference magnitude STFT replicating stft()'s framing: center padding,
    // Hamming window, then a naive O(n^2) DFT with a twiddle table.
    const auto reference = [&](int n_fft, int hop) {
      const int pad = n_fft / 2;
      std::vector<float> mono;
      mono.reserve(signal.size() + 2u * static_cast<std::size_t>(pad));
      mono.insert(mono.end(), static_cast<std::size_t>(pad), 0.f);
      mono.insert(mono.end(), signal.begin(), signal.end());
      mono.insert(mono.end(), static_cast<std::size_t>(pad), 0.f);
      const auto window = oa::dsp::make_window(n_fft, oa::dsp::WindowType::Hamming);
      const int n_frames = 1 + (static_cast<int>(mono.size()) - n_fft) / hop;
      const int n_bins = n_fft / 2 + 1;
      std::vector<double> tw_cos(static_cast<std::size_t>(n_fft));
      std::vector<double> tw_sin(static_cast<std::size_t>(n_fft));
      for (int j = 0; j < n_fft; ++j) {
        const double angle = -2.0 * kPi * static_cast<double>(j) / static_cast<double>(n_fft);
        tw_cos[static_cast<std::size_t>(j)] = std::cos(angle);
        tw_sin[static_cast<std::size_t>(j)] = std::sin(angle);
      }
      std::vector<std::vector<float>> out(
          static_cast<std::size_t>(n_frames),
          std::vector<float>(static_cast<std::size_t>(n_bins), 0.f));
      for (int f = 0; f < n_frames; ++f) {
        const int start = f * hop;
        for (int k = 0; k < n_bins; ++k) {
          double re = 0.0;
          double im = 0.0;
          int j = 0;
          for (int t = 0; t < n_fft; ++t) {
            // Round the windowed sample to float so the reference input matches
            // stft()'s float framing bit-for-bit; only the DFT algorithm differs.
            const float win_sample =
                mono[static_cast<std::size_t>(start + t)] * window[static_cast<std::size_t>(t)];
            const double x = static_cast<double>(win_sample);
            re += x * tw_cos[static_cast<std::size_t>(j)];
            im += x * tw_sin[static_cast<std::size_t>(j)];
            j += k;
            if (j >= n_fft) {
              j -= n_fft;
            }
          }
          out[static_cast<std::size_t>(f)][static_cast<std::size_t>(k)] =
              static_cast<float>(std::sqrt(re * re + im * im));
        }
      }
      return out;
    };

    for (int n_fft : {512, 400}) {
      const int hop = 160;
      oa::dsp::StftOptions sopt;
      sopt.n_fft = n_fft;
      sopt.hop_length = hop;
      sopt.win_length = n_fft;
      sopt.window = oa::dsp::WindowType::Hamming;
      sopt.center = true;
      auto sspec = oa::dsp::stft(exc, sopt);
      CHECK(sspec.ok());
      if (!sspec.ok()) {
        continue;
      }
      const int nbins = n_fft / 2 + 1;
      CHECK(sspec->n_bins == nbins);
      const auto ref = reference(n_fft, hop);
      CHECK(static_cast<int>(ref.size()) == sspec->n_frames);
      double worst = 0.0;
      for (int fi = 0; fi < sspec->n_frames && fi < static_cast<int>(ref.size()); ++fi) {
        for (int bi = 0; bi < nbins; ++bi) {
          const double got = static_cast<double>(sspec->at(fi, bi));
          const double expected =
              static_cast<double>(ref[static_cast<std::size_t>(fi)][static_cast<std::size_t>(bi)]);
          const double denom = std::fabs(expected) + 1e-6;
          worst = std::max(worst, std::fabs(got - expected) / denom);
        }
      }
      CHECK(worst <= 1e-3);
    }
  }
  std::cout << "[dsp] chirp_z OK\n";

  // Filter family: transfer-function spot checks + application.
  {
    auto lp = oa::dsp::biquad_lowpass(16000.0, 500.0);
    CHECK(lp.ok());
    const double dc = (lp->b0 + lp->b1 + lp->b2) / (1.0 + lp->a1 + lp->a2);
    CHECK(std::fabs(dc - 1.0) < 1e-6);
    auto hp = oa::dsp::biquad_highpass(16000.0, 500.0);
    CHECK(hp.ok());
    const double dc_hp = (hp->b0 + hp->b1 + hp->b2) / (1.0 + hp->a1 + hp->a2);
    CHECK(std::fabs(dc_hp) < 1e-6);
    CHECK(!oa::dsp::biquad_lowpass(16000.0, 9000.0).ok());  // beyond nyquist

    auto pk = oa::dsp::biquad_peaking(16000.0, 1000.0, 1.0, 12.0);
    CHECK(pk.ok());
    const double w0 = 2.0 * 3.14159265 * 1000.0 / 16000.0;
    const std::complex<double> z(std::cos(w0), -std::sin(w0));
    const std::complex<double> num(pk->b0 + pk->b1 * z + pk->b2 * (z * z));
    const std::complex<double> den(1.0 + pk->a1 * z + pk->a2 * (z * z));
    CHECK(std::fabs(std::abs(num / den) - std::pow(10.0, 12.0 / 20.0)) < 0.05);

    oa::AudioBuffer tone5k(8000, oa::AudioFormat{16000, 1});
    for (int i = 0; i < 8000; ++i) {
      tone5k.data()[i] = 0.5f * std::sin(2.f * 3.14159265f * 5000.f * static_cast<float>(i) / 16000.f);
    }
    auto filtered = oa::dsp::apply_biquad(tone5k, *lp, 2);
    CHECK(filtered.ok());
    double energy = 0.0;
    for (int i = 4000; i < 7900; ++i) {
      energy += static_cast<double>(filtered->data()[i]) * filtered->data()[i];
    }
    CHECK(std::sqrt(energy / 3900.0) < 0.02);  // tone far above cutoff dies

    auto fir = oa::dsp::apply_fir(tone5k, {1.f, 1.f, 1.f, 1.f});
    CHECK(fir.ok());
    CHECK(fir->num_frames() == tone5k.num_frames());

    oa::AudioBuffer sig(1000, oa::AudioFormat{16000, 1});
    for (int i = 0; i < 1000; ++i) {
      sig.data()[i] = std::sin(static_cast<float>(i) * 0.1f);
    }
    auto conv_id = oa::dsp::fft_convolve(sig, {1.f});
    CHECK(conv_id.ok());
    double d_id = 0.0;
    for (int i = 0; i < 1000; ++i) {
      d_id = std::max(d_id, static_cast<double>(std::fabs(conv_id->data()[i] - sig.data()[i])));
    }
    CHECK(d_id < 1e-3);
    auto c3 = oa::dsp::fft_convolve(sig, {1.f, 1.f, 1.f});
    auto f3 = oa::dsp::apply_fir(sig, {1.f, 1.f, 1.f});
    CHECK(c3.ok() && f3.ok());
    double d3 = 0.0;
    for (int i = 0; i < 1000; ++i) {
      d3 = std::max(d3, static_cast<double>(std::fabs(c3->data()[i] - f3->data()[i])));
    }
    CHECK(d3 < 1e-3);
  }
  std::cout << "[dsp] filters OK\n";

  // istft round-trip: x -> stft_complex -> istft ≈ x.
  {
    oa::dsp::StftOptions copt;
    auto cs = oa::dsp::stft_complex(buf, copt);
    CHECK(cs.ok());
    auto back = oa::dsp::istft(*cs);
    CHECK(back.ok());
    CHECK(back->num_frames() == buf.num_frames());
    double maxd = 0.0;
    for (int i = 1024; i < buf.num_frames() - 1024; ++i) {
      maxd = std::max(maxd, static_cast<double>(std::fabs(back->data()[i] - buf.data()[i])));
    }
    CHECK(maxd <= 2e-3);

    oa::dsp::StftOptions nopt;
    nopt.center = false;
    nopt.win_length = 400;
    nopt.window = oa::dsp::WindowType::Hamming;
    nopt.hop_length = 256;
    auto cs2 = oa::dsp::stft_complex(buf, nopt);
    CHECK(cs2.ok());
    auto back2 = oa::dsp::istft(*cs2);
    CHECK(back2.ok());
    CHECK(back2->num_frames() == (cs2->n_frames - 1) * 256 + 400);
    double maxd2 = 0.0;
    const int len2 = back2->num_frames();
    for (int i = 512; i < len2 - 512; ++i) {
      maxd2 = std::max(maxd2, static_cast<double>(std::fabs(back2->data()[i] - buf.data()[i])));
    }
    CHECK(maxd2 <= 2e-3);

    // Streaming istft: frame-by-frame equals batch istft.
    oa::dsp::StftOptions sopt;
    sopt.center = false;
    sopt.hop_length = 256;
    auto sfx = oa::dsp::stft_complex(buf, sopt);
    CHECK(sfx.ok());
    auto batch_s = oa::dsp::istft(*sfx);
    CHECK(batch_s.ok());
    auto stream = oa::dsp::IstftStream::create(512, 256, 512, oa::dsp::WindowType::Hann, 16000);
    CHECK(stream.ok());
    std::vector<float> samples;
    for (int f = 0; f < sfx->n_frames; ++f) {
      CHECK(stream->push(&sfx->re_at(f, 0), &sfx->im_at(f, 0), &samples));
    }
    CHECK(stream->flush(&samples));
    CHECK(samples.size() == static_cast<std::size_t>(batch_s->num_frames()));
    double sdiff = 0.0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
      sdiff = std::max(sdiff, static_cast<double>(std::fabs(samples[i] - batch_s->data()[i])));
    }
    CHECK(sdiff <= 1e-4);
    CHECK(!stream->push(sfx->re.data(), sfx->im.data(), &samples).ok());  // after flush
  }
  std::cout << "[dsp] istft OK\n";

  // Per-channel transforms keep the channels apart and invert to stereo.
  {
    oa::AudioBuffer stereo(8000, oa::AudioFormat{sr, 2});
    for (int i = 0; i < 8000; ++i) {
      stereo.data()[2 * i] =
          0.5f * std::sin(2.f * 3.14159265f * 440.f * static_cast<float>(i) / sr);
      stereo.data()[2 * i + 1] =
          0.3f * std::sin(2.f * 3.14159265f * 880.f * static_cast<float>(i) / sr + 0.7f);
    }
    oa::dsp::StftOptions opt;
    opt.n_fft = 512;
    opt.hop_length = 128;

    auto mags = oa::dsp::stft_channels(stereo, opt);
    CHECK(mags.ok());
    CHECK(mags->size() == 2);
    auto mixed = oa::dsp::stft(stereo, opt);
    CHECK(mixed.ok());
    double mix_diff = 0.0;
    for (int c = 0; c < 2 && mags->size() == 2; ++c) {
      // Each entry is the transform of that channel alone, bit for bit.
      oa::AudioBuffer one(8000, oa::AudioFormat{sr, 1});
      for (int i = 0; i < 8000; ++i) {
        one.data()[i] = stereo.data()[2 * i + c];
      }
      auto single = oa::dsp::stft(one, opt);
      CHECK(single.ok());
      CHECK((*mags)[c].n_frames == single->n_frames && (*mags)[c].n_bins == single->n_bins);
      CHECK((*mags)[c].hop_length == single->hop_length && (*mags)[c].n_fft == single->n_fft);
      CHECK((*mags)[c].source_format.num_channels == 1);
      CHECK((*mags)[c].source_format.sample_rate == single->source_format.sample_rate);
      CHECK(std::memcmp((*mags)[c].data.data(), single->data.data(),
                        single->data.size() * sizeof(float)) == 0);
      // ... which is not what the downmixing stft() returns.
      CHECK(mixed->data.size() == single->data.size());
      for (std::size_t k = 0; k < single->data.size(); ++k) {
        mix_diff = std::max(mix_diff, static_cast<double>(std::fabs(mixed->data[k] - (*mags)[c].data[k])));
      }
    }
    CHECK(mix_diff > 1e-3);

    auto specs = oa::dsp::stft_complex_channels(stereo, opt);
    CHECK(specs.ok());
    CHECK(specs->size() == 2);
    CHECK((*specs)[0].n_frames == (*specs)[1].n_frames && (*specs)[0].n_bins == (*specs)[1].n_bins);
    auto back = oa::dsp::istft_channels(*specs);
    CHECK(back.ok());
    CHECK(back->num_channels() == 2 && back->sample_rate() == sr);
    CHECK(back->num_frames() > 7800 && back->num_frames() <= 8000);
    double err = 0.0;
    for (int i = 600; i + 600 < back->num_frames(); ++i) {
      for (int c = 0; c < 2; ++c) {
        err = std::max(err, static_cast<double>(std::fabs(
                                back->data()[2 * i + c] - stereo.data()[2 * i + c])));
      }
    }
    CHECK(err <= 2e-3);

    // A mono input gives one spectrogram equal to stft().
    auto mono = oa::dsp::stft_channels(buf, opt);
    CHECK(mono.ok() && mono->size() == 1);
    CHECK(std::memcmp((*mono)[0].data.data(), mixed->data.data(),
                      std::min((*mono)[0].data.size(), mixed->data.size()) * sizeof(float)) != 0);
    CHECK((*mono)[0].n_frames > 0);

    // Channels invert independently: 4 threads must match 1 bit for bit.
    oa::setNumThreads(4);
    auto back4 = oa::dsp::istft_channels(*specs);
    oa::setNumThreads(1);
    CHECK(back4.ok() && back4->num_samples() == back->num_samples());
    CHECK(std::memcmp(back4->data(), back->data(), back->num_samples() * sizeof(float)) == 0);

    CHECK(!oa::dsp::istft_channels({}).ok());
    std::vector<oa::dsp::ComplexSpectrogram> mismatched = *specs;
    mismatched[1].n_fft = 256;
    CHECK(!oa::dsp::istft_channels(mismatched).ok());
    // Shorter than the window fails the same way stft() does.
    oa::AudioBuffer tiny(64, oa::AudioFormat{sr, 2});
    oa::dsp::StftOptions no_center = opt;
    no_center.center = false;
    CHECK(!oa::dsp::stft_channels(tiny, no_center).ok());
    CHECK(!oa::dsp::stft(tiny, no_center).ok());
  }
  std::cout << "[dsp] multichannel OK\n";

  // Griffin-Lim drives the magnitude spectrum back onto the target.
  {
    // Vowel-like: harmonics of a slowly wandering F0 under a slow envelope.
    oa::AudioBuffer x(sr, oa::AudioFormat{sr, 1});
    double phase = 0.0;
    for (int i = 0; i < sr; ++i) {
      const double t = static_cast<double>(i) / sr;
      phase += 2.0 * 3.14159265358979323846 * (150.0 + 25.0 * std::sin(2 * 3.14159265358979323846 * 1.5 * t)) / sr;
      double s = 0.0;
      for (int h = 1; h <= 12; ++h) {
        s += std::sin(h * phase) / h;
      }
      x.data()[i] = static_cast<float>(
          0.08 * s * (0.6 + 0.4 * std::sin(2 * 3.14159265358979323846 * 2.0 * t)));
    }

    oa::dsp::StftOptions opt;
    opt.n_fft = 512;
    opt.hop_length = 128;
    const auto target = oa::dsp::stft(x, opt);
    CHECK(target.ok());
    const auto rel_err = [&](const oa::AudioBuffer& y) {
      const auto got = oa::dsp::stft(y, opt);
      double num = 0.0;
      double den = 0.0;
      for (std::size_t k = 0; k < target->data.size(); ++k) {
        const double d = static_cast<double>(got->data[k]) - target->data[k];
        num += d * d;
        den += static_cast<double>(target->data[k]) * target->data[k];
      }
      return std::sqrt(num / den);
    };
    const auto rms = [](const oa::AudioBuffer& b) {
      double e = 0.0;
      for (int i = 0; i < b.num_frames(); ++i) {
        e += static_cast<double>(b.data()[i]) * b.data()[i];
      }
      return std::sqrt(e / std::max(1, b.num_frames()));
    };

    float errs[3] = {0.f, 0.f, 0.f};
    oa::AudioBuffer recon;
    const int counts[3] = {0, 32, 100};
    for (int r = 0; r < 3; ++r) {
      oa::dsp::GriffinLimOptions gl;
      gl.iterations = counts[r];
      auto y = oa::dsp::griffin_lim(*target, opt, gl);
      CHECK(y.ok());
      CHECK(y->num_channels() == 1 && y->sample_rate() == sr);
      CHECK(y->num_frames() == oa::dsp::istft(*oa::dsp::stft_complex(x, opt))->num_frames());
      errs[r] = static_cast<float>(rel_err(*y));
      if (r == 1) {
        CHECK(std::fabs(rms(*y) - rms(x)) < 0.15 * rms(x));
        recon = *y;
      }
    }
    // Monotone convergence, most of it in the first rounds.
    CHECK(errs[0] > 0.5f);
    CHECK(errs[1] < 0.4f * errs[0]);
    CHECK(errs[2] < errs[1]);

    // Deterministic for a given seed; another seed gives another estimate.
    oa::dsp::GriffinLimOptions gl32;
    gl32.iterations = 32;
    CHECK(oa::dsp::griffin_lim(*target, opt, gl32)->num_samples() == recon.num_samples());
    CHECK(std::memcmp(oa::dsp::griffin_lim(*target, opt, gl32)->data(), recon.data(),
                      recon.num_samples() * sizeof(float)) == 0);
    gl32.seed = 7u;
    CHECK(std::memcmp(oa::dsp::griffin_lim(*target, opt, gl32)->data(), recon.data(),
                      recon.num_samples() * sizeof(float)) != 0);
    gl32.seed = 7u;
    gl32.iterations = 8;
    CHECK(static_cast<float>(rel_err(*oa::dsp::griffin_lim(*target, opt, gl32))) < errs[0]);

    // A hand-built spectrogram (no n_fft / hop metadata) is accepted.
    oa::Spectrogram bare;
    bare.n_frames = target->n_frames;
    bare.n_bins = target->n_bins;
    bare.data = target->data;
    CHECK(oa::dsp::griffin_lim(bare, opt).ok());

    CHECK(!oa::dsp::griffin_lim(oa::Spectrogram{}, opt).ok());
    oa::dsp::StftOptions other = opt;
    other.n_fft = 256;
    CHECK(!oa::dsp::griffin_lim(*target, other).ok());
    other = opt;
    other.hop_length = 100;
    CHECK(!oa::dsp::griffin_lim(*target, other).ok());
    oa::dsp::GriffinLimOptions bad;
    bad.iterations = -1;
    CHECK(!oa::dsp::griffin_lim(*target, opt, bad).ok());
  }
  std::cout << "[dsp] griffin_lim OK\n";

  // Time stretch (WSOLA): duration changes, pitch does not; segments are
  // real input segments near their nominal position.
  {
    const auto make_harmonic = [&](double f0, int frames, int channels, float amp2) {
      oa::AudioBuffer b(frames, oa::AudioFormat{sr, channels});
      for (int i = 0; i < frames; ++i) {
        float s = 0.f;
        for (int h = 1; h <= 12; ++h) {
          s += std::sin(2.f * 3.14159265f * static_cast<float>(f0 * h) * i / sr) / h;
        }
        b.data()[static_cast<std::size_t>(i) * channels] = 0.08f * s;
        if (channels == 2) {
          b.data()[static_cast<std::size_t>(i) * 2 + 1] =
              amp2 * std::sin(2.f * 3.14159265f * static_cast<float>(2 * f0) * i / sr);
        }
      }
      return b;
    };
    const auto median_f0 = [](const oa::AudioBuffer& b) {
      oa::analysis::PitchOptions po;
      po.fmax = 400.f;
      auto r = oa::analysis::pitchF0(b, po);
      std::vector<float> v;
      for (float f : r->f0_hz) {
        if (f > 0.f) {
          v.push_back(f);
        }
      }
      CHECK(!v.empty());
      if (v.empty()) {
        return 0.f;
      }
      std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
      return v[v.size() / 2];
    };
    const auto rms = [](const oa::AudioBuffer& b) {
      double e = 0.0;
      for (int i = 0; i < b.num_frames(); ++i) {
        e += static_cast<double>(b.data()[i]) * b.data()[i];
      }
      return std::sqrt(e / std::max(1, b.num_frames()));
    };
    // Best normalized correlation of one output frame with any input
    // segment within +-tolerance of its nominal position.
    const auto frame_match = [&](const oa::AudioBuffer& x, const oa::AudioBuffer& y, int frame,
                                 int out_pos, double nominal) {
      std::vector<float> seg(static_cast<std::size_t>(frame));
      double seg_e = 0.0;
      for (int i = 0; i < frame; ++i) {
        const float w = 0.5f - 0.5f * std::cos(2.f * 3.14159265f * i / frame);
        seg[static_cast<std::size_t>(i)] = y.data()[out_pos + i] * w;
        seg_e += static_cast<double>(seg[static_cast<std::size_t>(i)]) * seg[i];
      }
      double best = -1.0;
      const int lo = std::max(0, static_cast<int>(nominal) - 400);
      const int hi = std::min(x.num_frames() - frame, static_cast<int>(nominal) + 400);
      for (int p = lo; p <= hi; ++p) {
        double num = 0.0;
        double e = 0.0;
        for (int i = 0; i < frame; ++i) {
          const float w = 0.5f - 0.5f * std::cos(2.f * 3.14159265f * i / frame);
          const double v = static_cast<double>(x.data()[p + i]) * w;
          num += v * seg[static_cast<std::size_t>(i)];
          e += v * v;
        }
        best = std::max(best, num / (std::sqrt(seg_e * e) + 1e-12));
      }
      return best;
    };

    const oa::AudioBuffer tone = make_harmonic(150.0, 2 * sr, 1, 0.f);
    oa::dsp::TimeStretchOptions topt;
    const int frame = 512;   // 32 ms at 16 kHz: what the zeroed options resolve to
    const int hop = 256;
    topt.frame_length = frame;
    topt.hop_length = hop;
    for (const double rate : {0.75, 1.5, 2.0}) {
      auto y = oa::dsp::time_stretch(tone, rate, topt);
      CHECK(y.ok());
      CHECK(y->num_frames() == static_cast<int>(std::lround(tone.num_frames() / rate)));
      CHECK(y->sample_rate() == sr && y->num_channels() == 1);
      CHECK(std::fabs(median_f0(*y) - 150.f) < 3.f);
      CHECK(std::fabs(rms(*y) - rms(tone)) < 0.15 * rms(tone));
      // Interior output frames are (near) copies of input segments.
      int good = 0;
      int total = 0;
      for (int k = 8; k * hop + frame <= y->num_frames() - 8; k += 7) {
        ++total;
        const double nominal = k * rate * hop;
        if (frame_match(tone, *y, frame, k * hop, nominal) >= 0.9) {
          ++good;
        }
      }
      CHECK(total > 3);
      CHECK(good * 10 >= total * 9);
    }

    // Rates far outside 0.5-2x still keep length and pitch.
    for (const double rate : {0.25, 0.5, 3.0, 6.0}) {
      auto y = oa::dsp::time_stretch(tone, rate, topt);
      CHECK(y.ok());
      if (!y.ok()) {
        continue;
      }
      CHECK(y->num_frames() == static_cast<int>(std::lround(tone.num_frames() / rate)));
      CHECK(std::fabs(median_f0(*y) - 150.f) < 4.f);
      CHECK(std::fabs(rms(*y) - rms(tone)) < 0.2 * rms(tone));
    }

    // Transient protection: a click train keeps all clicks, sharp, and
    // spaced by 1/rate even when the rate is far from unity.
    {
      const int seconds = 3;
      oa::AudioBuffer clicks(seconds * sr, oa::AudioFormat{sr, 1});
      const int spacing_in = sr / 2;
      for (int i = 0; i < clicks.num_frames(); ++i) {
        clicks.data()[i] = 0.f;
      }
      for (int c = 0; c < seconds * 2; ++c) {
        const int at = c * spacing_in + spacing_in / 4;
        for (int i = 0; i < 80 && at + i < clicks.num_frames(); ++i) {
          clicks.data()[at + i] += 0.9f * std::exp(-static_cast<float>(i) / 12.f);
        }
      }
      // Slow-down direction: the transient lock keeps every click, and the
      // monotonicity guard stops the search rewinding into an attack it has
      // already played. (Speed-up protects attacks with transient-aware
      // window switching instead — see the SPRINT-01 block below.)
      for (const double rate : {0.5}) {
        auto y = oa::dsp::time_stretch(clicks, rate, topt);
        CHECK(y.ok());
        if (!y.ok()) {
          continue;
        }
        CHECK(y->num_frames() == static_cast<int>(std::lround(clicks.num_frames() / rate)));
        std::vector<int> peaks;
        const int gap = sr / 25;
        for (int i = 1; i + 1 < y->num_frames(); ++i) {
          if (y->data()[i] > 0.25f && y->data()[i] >= y->data()[i - 1] &&
              y->data()[i] > y->data()[i + 1]) {
            if (peaks.empty() || i - peaks.back() > gap) {
              peaks.push_back(i);
            }
          }
        }
        CHECK(peaks.size() == 6);
        const double spacing_out = static_cast<double>(spacing_in) / rate;
        for (std::size_t i = 1; i < peaks.size(); ++i) {
          CHECK(std::fabs((peaks[i] - peaks[i - 1]) - spacing_out) < 0.15 * spacing_out);
        }
      }
    }

    // SPRINT-01: transient protection must hold outside 0.5-1x as well —
    // 0.25x must not repeat attacks (the lock currently stops at 0.5x), and
    // 2x must not dilute them away at the analysis-window edges.
    for (const double rate : {0.25, 2.0}) {
      const int seconds = 3;
      oa::AudioBuffer clicks(seconds * sr, oa::AudioFormat{sr, 1});
      const int spacing_in = sr / 2;
      for (int i = 0; i < clicks.num_frames(); ++i) {
        clicks.data()[i] = 0.f;
      }
      for (int c = 0; c < seconds * 2; ++c) {
        const int at = c * spacing_in + spacing_in / 4;
        for (int i = 0; i < 80 && at + i < clicks.num_frames(); ++i) {
          clicks.data()[at + i] += 0.9f * std::exp(-static_cast<float>(i) / 12.f);
        }
      }
      auto y = oa::dsp::time_stretch(clicks, rate, topt);
      CHECK(y.ok());
      if (!y.ok()) {
        continue;
      }
      CHECK(y->num_frames() == static_cast<int>(std::lround(clicks.num_frames() / rate)));
      std::vector<int> peaks;
      const int gap = sr / 25;
      for (int i = 1; i + 1 < y->num_frames(); ++i) {
        if (y->data()[i] > 0.25f && y->data()[i] >= y->data()[i - 1] &&
            y->data()[i] > y->data()[i + 1]) {
          if (peaks.empty() || i - peaks.back() > gap) {
            peaks.push_back(i);
          }
        }
      }
      CHECK(peaks.size() == 6);
      for (int p : peaks) {
        CHECK(y->data()[p] > 0.4f);  // attacks stay sharp, not diluted
      }
      const double spacing_out = static_cast<double>(spacing_in) / rate;
      for (std::size_t i = 1; i < peaks.size(); ++i) {
        CHECK(std::fabs((peaks[i] - peaks[i - 1]) - spacing_out) < 0.15 * spacing_out);
      }
    }

    // Polyphonic material: both partials survive a stretch (no smearing of
    // one into the other).
    {
      oa::AudioBuffer poly(2 * sr, oa::AudioFormat{sr, 1});
      for (int i = 0; i < poly.num_frames(); ++i) {
        const double t = static_cast<double>(i) / sr;
        poly.data()[i] = static_cast<float>(0.35 * std::sin(2.0 * 3.14159265358979 * 220.0 * t) +
                                            0.35 * std::sin(2.0 * 3.14159265358979 * 330.0 * t));
      }
      for (const double rate : {0.25, 3.0}) {
        auto y = oa::dsp::time_stretch(poly, rate, topt);
        CHECK(y.ok());
        if (!y.ok()) {
          continue;
        }
        CHECK(y->num_frames() == static_cast<int>(std::lround(poly.num_frames() / rate)));
        auto spec = oa::dsp::stft(*y);
        CHECK(spec.ok());
        if (spec.ok()) {
          const double bin_hz = static_cast<double>(sr) / spec->n_fft;
          const int b220 = static_cast<int>(std::lround(220.0 / bin_hz));
          const int b330 = static_cast<int>(std::lround(330.0 / bin_hz));
          const int b500 = static_cast<int>(std::lround(500.0 / bin_hz));
          double e220 = 0.0;
          double e330 = 0.0;
          double e500 = 0.0;
          for (int t = 0; t < spec->n_frames; ++t) {
            e220 += spec->at(t, b220);
            e330 += spec->at(t, b330);
            e500 += spec->at(t, b500);
          }
          CHECK(e220 > 4.0 * e500);
          CHECK(e330 > 4.0 * e500);
        }
      }
    }

    // rate == 1 is an exact copy.
    auto same = oa::dsp::time_stretch(tone, 1.0);
    CHECK(same.ok() && same->num_samples() == tone.num_samples());
    CHECK(std::memcmp(same->data(), tone.data(), tone.num_samples() * sizeof(float)) == 0);

    // Stereo keeps one timing for both channels and each channel's content.
    const oa::AudioBuffer stereo = make_harmonic(150.0, 2 * sr, 2, 0.1f);
    auto wide = oa::dsp::time_stretch(stereo, 1.5);
    CHECK(wide.ok());
    CHECK(wide->num_channels() == 2 && wide->sample_rate() == sr);
    CHECK(wide->num_frames() == static_cast<int>(std::lround(stereo.num_frames() / 1.5)));
    oa::setNumThreads(4);
    auto wide4 = oa::dsp::time_stretch(stereo, 1.5);
    oa::setNumThreads(1);
    CHECK(std::memcmp(wide4->data(), wide->data(), wide->num_samples() * sizeof(float)) == 0);
    oa::AudioBuffer right(wide->num_frames(), oa::AudioFormat{sr, 1});
    for (int i = 0; i < wide->num_frames(); ++i) {
      right.data()[i] = wide->data()[2 * i + 1];
    }
    CHECK(std::fabs(median_f0(right) - 300.f) < 6.f);

    // Shorter than one window and odd rates still produce exact lengths.
    auto brief = oa::dsp::time_stretch(make_harmonic(150.0, 100, 1, 0.f), 1.5);
    CHECK(brief.ok() && brief->num_frames() == 67);
    auto tiny = oa::dsp::time_stretch(make_harmonic(150.0, 3000, 1, 0.f), 1.234567);
    CHECK(tiny.ok() && tiny->num_frames() == static_cast<int>(std::lround(3000 / 1.234567)));

    CHECK(!oa::dsp::time_stretch(tone, 0.0).ok());
    CHECK(!oa::dsp::time_stretch(tone, -1.0).ok());
    CHECK(!oa::dsp::time_stretch(tone, std::nan("")).ok());
    CHECK(!oa::dsp::time_stretch(tone, 0.1).ok());
    CHECK(!oa::dsp::time_stretch(tone, 9.0).ok());
    CHECK(!oa::dsp::time_stretch(oa::AudioBuffer{}, 1.5).ok());
    oa::dsp::TimeStretchOptions bad;
    bad.frame_length = 2;
    CHECK(!oa::dsp::time_stretch(tone, 1.5, bad).ok());
    bad = oa::dsp::TimeStretchOptions{};
    bad.hop_length = 1024;
    CHECK(!oa::dsp::time_stretch(tone, 1.5, bad).ok());
  }
  std::cout << "[dsp] time_stretch OK\n";

  // Pitch shift moves F0 by the requested interval and keeps the duration.
  {
    oa::AudioBuffer v(2 * sr, oa::AudioFormat{sr, 1});
    for (int i = 0; i < v.num_frames(); ++i) {
      float s = 0.f;
      for (int h = 1; h <= 12; ++h) {
        s += std::sin(2.f * 3.14159265f * 150.f * h * i / sr) / h;
      }
      v.data()[i] = 0.08f * s;
    }
    const auto f0_of = [](const oa::AudioBuffer& b, float fmin, float fmax,
                          int frame_length = 640) {
      oa::analysis::PitchOptions po;
      po.fmin = fmin;
      po.fmax = fmax;
      po.frame_length = frame_length;
      auto r = oa::analysis::pitchF0(b, po);
      std::vector<float> f;
      for (float q : r->f0_hz) {
        if (q > 0.f) {
          f.push_back(q);
        }
      }
      if (f.empty()) {
        return 0.f;
      }
      std::nth_element(f.begin(), f.begin() + f.size() / 2, f.end());
      return f[f.size() / 2];
    };
    auto zero = oa::dsp::pitch_shift(v, 0.0);
    CHECK(zero.ok() && std::memcmp(zero->data(), v.data(), v.num_samples() * sizeof(float)) == 0);
    // Rises and moderate drops within a quarter tone.
    for (const double semitones : {-5.0, -1.0, 3.0, 7.0, 12.0}) {
      auto y = oa::dsp::pitch_shift(v, semitones);
      CHECK(y.ok());
      CHECK(y->sample_rate() == sr && y->num_channels() == 1);
      CHECK(std::abs(y->num_frames() - v.num_frames()) <= 4);
      const float want = 150.f * static_cast<float>(std::pow(2.0, semitones / 12.0));
      const float got = f0_of(*y, 80.f, 500.f);
      CHECK(std::fabs(1200.f * std::log2(got / want)) < 50.f);
    }
    // An octave down: the longer analysis window covers the 75 Hz period,
    // which the default 640-frame one does not reach with fmin 80.
    oa::dsp::TimeStretchOptions long_frame;
    long_frame.frame_length = 1024;
    long_frame.hop_length = 256;
    long_frame.tolerance = 256;
    auto down = oa::dsp::pitch_shift(v, -12.0, long_frame);
    CHECK(down.ok());
    CHECK(std::fabs(1200.f * std::log2(f0_of(*down, 60.f, 200.f, 1024) / 75.f)) < 50.f);
    // Two-octave jumps: the extremes of the usable range. +24 drives the
    // stretch at rate 0.25 (deep slow-down), -24 at rate 4.0 (speed-up); both
    // must still land on pitch with the duration intact.
    auto up2 = oa::dsp::pitch_shift(v, 24.0);
    CHECK(up2.ok());
    CHECK(up2->sample_rate() == sr && up2->num_channels() == 1);
    CHECK(std::abs(up2->num_frames() - v.num_frames()) <= 4);
    CHECK(std::fabs(1200.f * std::log2(f0_of(*up2, 300.f, 900.f) / 600.f)) < 50.f);
    auto down2 = oa::dsp::pitch_shift(v, -24.0, long_frame);
    CHECK(down2.ok());
    CHECK(std::abs(down2->num_frames() - v.num_frames()) <= 4);
    CHECK(std::fabs(1200.f * std::log2(f0_of(*down2, 25.f, 100.f, 1024) / 37.5f)) < 50.f);
    CHECK(!oa::dsp::pitch_shift(v, std::nan("")).ok());
    CHECK(!oa::dsp::pitch_shift(v, 40.0).ok());
    CHECK(!oa::dsp::pitch_shift(oa::AudioBuffer{}, 3.0).ok());
  }
  std::cout << "[dsp] pitch_shift OK\n";

  // real_autocorrelation shares one zero-padded workspace per thread: a call
  // with a smaller n right after a larger one must not see the old tail
  // (it would turn the linear correlation into a circular one).
  {
    std::vector<float> long_x(640);
    std::vector<float> short_x(512);
    for (int i = 0; i < 640; ++i) {
      long_x[static_cast<std::size_t>(i)] = 0.4f * std::sin(2.f * 3.14159265f * 150.f * i / sr);
    }
    for (int i = 0; i < 512; ++i) {
      short_x[static_cast<std::size_t>(i)] = 0.4f * std::sin(2.f * 3.14159265f * 220.f * i / sr);
    }
    const int max_lag = 200;
    std::vector<double> warm(201), got(201), want(201);
    oa::dsp::real_autocorrelation(long_x.data(), 640, max_lag, warm.data());
    oa::dsp::real_autocorrelation(short_x.data(), 512, max_lag, got.data());
    // Independent reference: zero-pad to 1024 and correlate directly.
    for (int lag = 0; lag <= max_lag; ++lag) {
      double c = 0.0;
      for (int i = 0; i + lag < 512; ++i) {
        c += static_cast<double>(short_x[static_cast<std::size_t>(i)]) *
             short_x[static_cast<std::size_t>(i + lag)];
      }
      want[static_cast<std::size_t>(lag)] = c;
    }
    double err = 0.0;
    for (int lag = 0; lag <= max_lag; ++lag) {
      err = std::max(err, std::fabs(got[static_cast<std::size_t>(lag)] -
                                    want[static_cast<std::size_t>(lag)]) /
                              want[0]);
    }
    CHECK(err < 1e-9);
  }

  // SIMD dispatch: the AVX2 paths must agree with the scalar fallback
  // (OA_DISABLE_SIMD=1) — the environment switch is also what the benchmark
  // uses for before/after numbers.
  {
    oa::AudioBuffer sig(400, oa::AudioFormat{16000, 1});
    for (int i = 0; i < sig.num_frames(); ++i) {
      sig.data()[i] = 0.7f * std::sin(0.05f * static_cast<float>(i)) +
                      0.1f * std::cos(0.31f * static_cast<float>(i));
    }
    std::vector<float> taps(31);
    for (std::size_t t = 0; t < taps.size(); ++t) {
      taps[t] = static_cast<float>((t % 2 == 0 ? 1.0 : -1.0) / (1.0 + static_cast<double>(t)));
    }
    const auto fast_fir = oa::dsp::apply_fir(sig, taps);
    const auto fast_spec = oa::dsp::stft(sig);
    set_simd_env("1");
    const auto slow_fir = oa::dsp::apply_fir(sig, taps);
    const auto slow_spec = oa::dsp::stft(sig);
    set_simd_env("");
    CHECK(fast_fir.ok() && slow_fir.ok() && fast_spec.ok() && slow_spec.ok());
    if (fast_fir.ok() && slow_fir.ok()) {
      double diff = 0.0;
      for (int i = 0; i < fast_fir->num_frames(); ++i) {
        diff = std::max(diff, static_cast<double>(std::fabs(
                                 fast_fir->data()[i] - slow_fir->data()[i])));
      }
      CHECK(diff < 1e-5);
    }
    if (fast_spec.ok() && slow_spec.ok()) {
      double diff = 0.0;
      for (std::size_t i = 0; i < fast_spec->data.size(); ++i) {
        diff = std::max(diff, static_cast<double>(std::fabs(
                                 fast_spec->data[i] - slow_spec->data[i])));
      }
      CHECK(diff < 1e-6);
    }
  }

  // The AVX2 FFT butterflies are elementwise-identical to the scalar loop, so
  // the pure-double ACF via SIMD dispatch should track the OA_DISABLE_SIMD=1
  // path closely — but not necessarily bit-for-bit. The "scalar" path is still
  // built with -O3 and auto-vectorized by the compiler, and on some toolchains
  // (observed on GitHub ubuntu-latest with GNU 15.2.0) the auto-vectorized
  // scalar loop and the explicit AVX2 kernel round ~1 ULP apart, even though
  // both match an independent O(n^2) DFT reference to ~1e-15. Bit-identity
  // between two independently-compiled floating-point paths is not a portable
  // guarantee, so instead of exact equality we assert:
  //   (a) the two dispatch paths agree to a tight relative tolerance (1e-12,
  //       normalized by lag-0 energy) — still catches O(1) structural bugs
  //       such as an a/b swap, and
  //   (b) each path matches the DFT reference to 1e-8 — the real correctness
  //       gate that would flag a genuine miscompile.
  // report() prints divergence data only when the paths are not bit-identical,
  // keeping clean runs quiet while still capturing toolchain differences. The
  // extra sizes/inputs show whether any split is size- or data-specific.
  // (SPRINT-02 TASK-003; tolerance relaxed for the v1.1.0 CI fix.)
  {
    const auto acf_pair = [](const std::vector<float>& x, int max_lag, std::vector<double>& a,
                             std::vector<double>& b) {
      const int n = static_cast<int>(x.size());
      a.assign(static_cast<std::size_t>(max_lag) + 1, 0.0);
      b.assign(static_cast<std::size_t>(max_lag) + 1, 0.0);
      set_simd_env("");  // explicit: run (a) with SIMD dispatch enabled
      oa::dsp::real_autocorrelation(x.data(), n, max_lag, a.data());
      set_simd_env("1");  // run (b) with SIMD disabled (auto-vectorized scalar path)
      oa::dsp::real_autocorrelation(x.data(), n, max_lag, b.data());
      set_simd_env("");
    };
    const auto dft_ref = [](const std::vector<float>& x, int max_lag) {
      const int n = static_cast<int>(x.size());
      std::vector<double> ref(static_cast<std::size_t>(max_lag) + 1, 0.0);
      for (int lag = 0; lag <= max_lag; ++lag) {
        double c = 0.0;
        for (int i = 0; i + lag < n; ++i) {
          c += static_cast<double>(x[static_cast<std::size_t>(i)]) *
               static_cast<double>(x[static_cast<std::size_t>(i + lag)]);
        }
        ref[static_cast<std::size_t>(lag)] = c;
      }
      return ref;
    };
    const auto rel_dev = [](const std::vector<double>& got, const std::vector<double>& ref) {
      double err = 0.0;
      for (std::size_t i = 0; i < got.size(); ++i) {
        err = std::max(err, std::fabs(got[i] - ref[i]) / ref[0]);
      }
      return err;
    };
    const auto report = [&](const char* label, const std::vector<double>& a,
                            const std::vector<double>& b, const std::vector<double>& ref) {
      std::size_t ndiff = 0;
      int first = -1;
      for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i] != b[i]) {
          if (first < 0) {
            first = static_cast<int>(i);
          }
          ++ndiff;
        }
      }
      if (ndiff == 0) {
        return;  // bit-identical: keep clean runs quiet
      }
      const std::size_t f = static_cast<std::size_t>(first);
      std::cerr << "[simd-acf] " << label << ": " << ndiff << "/" << a.size() << " lags differ; "
                << "first at lag " << first << " simd=" << std::setprecision(17) << a[f] << " scalar="
                << b[f] << " absdiff=" << std::fabs(a[f] - b[f]) << "; maxrel_ab="
                << std::setprecision(6) << rel_dev(a, b) << " simd_vs_ref=" << rel_dev(a, ref)
                << " scalar_vs_ref=" << rel_dev(b, ref) << std::defaultfloat << "\n";
    };

    // Case 1 — the exact CI failure: n=1024 dual-tone.
    {
      const int n = 1024;
      std::vector<float> x(static_cast<std::size_t>(n));
      for (int i = 0; i < n; ++i) {
        x[static_cast<std::size_t>(i)] =
            0.6f * std::sin(0.021f * static_cast<float>(i)) +
            0.2f * std::cos(0.13f * static_cast<float>(i) + 1.0f);
      }
      const int max_lag = n / 2 - 1;
      std::vector<double> a, b;
      acf_pair(x, max_lag, a, b);
      const std::vector<double> ref = dft_ref(x, max_lag);
      report("n=1024 signal", a, b, ref);
      CHECK(rel_dev(a, b) < 1e-12);
      CHECK(rel_dev(a, ref) < 1e-8);
      CHECK(rel_dev(b, ref) < 1e-8);
    }
    // Isolation — smaller n, impulse input (flat spectrum, sparse data).
    {
      const int n = 256;
      std::vector<float> x(static_cast<std::size_t>(n), 0.0f);
      x[0] = 1.0f;
      const int max_lag = n / 2 - 1;
      std::vector<double> a, b;
      acf_pair(x, max_lag, a, b);
      const std::vector<double> ref = dft_ref(x, max_lag);
      report("n=256 impulse", a, b, ref);
      CHECK(rel_dev(a, b) < 1e-12);
      CHECK(rel_dev(a, ref) < 1e-8);
      CHECK(rel_dev(b, ref) < 1e-8);
    }
    // Isolation — larger n, pure tone (more butterfly stages).
    {
      const int n = 4096;
      std::vector<float> x(static_cast<std::size_t>(n));
      for (int i = 0; i < n; ++i) {
        x[static_cast<std::size_t>(i)] =
            0.5f * std::sin(2.0f * 3.14159265f * 220.0f * static_cast<float>(i) / 16000.0f);
      }
      const int max_lag = n / 2 - 1;
      std::vector<double> a, b;
      acf_pair(x, max_lag, a, b);
      const std::vector<double> ref = dft_ref(x, max_lag);
      report("n=4096 tone", a, b, ref);
      CHECK(rel_dev(a, b) < 1e-12);
      CHECK(rel_dev(a, ref) < 1e-8);
      CHECK(rel_dev(b, ref) < 1e-8);
    }
  }

  std::cout << "[dsp] acf OK\n";
  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_dsp OK\n";
  return 0;
}
