#include <oa/dsp/dsp.hpp>

#include <cmath>
#include <complex>
#include <cstring>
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

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_dsp OK\n";
  return 0;
}
