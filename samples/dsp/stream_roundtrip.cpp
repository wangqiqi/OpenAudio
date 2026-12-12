// Invertible spectral processing: batch stft_complex -> istft round-trip,
// streaming STFT matching batch bit-for-bit, frame-by-frame streaming
// istft, and per-channel transforms that keep a stereo signal apart.
#include <oa/dsp/dsp.hpp>

#include "common/sample_utils.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <utility>
#include <vector>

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

int main() {
  using namespace oa;
  auto buf = samples::make_tone(16000, 0.5, 440.f, 0.3f);

  dsp::StftOptions opt;
  opt.n_fft = 512;
  opt.hop_length = 160;

  // Batch complex round-trip (interior samples; the edges fade in/out).
  auto cspec = expect(dsp::stft_complex(buf, opt), "stft_complex");
  auto back = expect(dsp::istft(cspec), "istft");
  double max_err = 0.0;
  for (int i = 512; i < buf.num_frames() - 512; ++i) {
    max_err = std::max(max_err, static_cast<double>(std::fabs(back.data()[i] - buf.data()[i])));
  }
  std::cout << "batch stft_complex -> istft interior max err = " << max_err << "\n";

  // Streaming STFT with odd chunk sizes reproduces the batch output
  // bit-for-bit.
  auto stream = expect(dsp::StftStream::create(opt), "StftStream::create");
  oa::Spectrogram acc;
  int fed = 0;
  int ci = 0;
  const int chunks[] = {1, 137, 3, 251, 64};
  while (fed < buf.num_frames()) {
    int n = std::min(chunks[ci % 5], buf.num_frames() - fed);
    if (auto st = stream.push(buf.data() + fed, n, &acc); !st.ok()) {
      std::cerr << st.message() << "\n";
      return 1;
    }
    fed += n;
    ++ci;
  }
  if (auto st = stream.flush(&acc); !st.ok()) {
    std::cerr << st.message() << "\n";
    return 1;
  }
  auto batch = expect(dsp::stft(buf, opt), "stft");
  const bool identical = acc.data == batch.data && acc.n_frames == batch.n_frames;
  std::cout << "streaming stft == batch: " << (identical ? "yes" : "no")
            << " (frames=" << acc.n_frames << ")\n";

  // Frame-by-frame streaming istft equals the batch inverse (center=false
  // framing — the streaming inverse has no head padding to model).
  dsp::StftOptions fopt = opt;
  fopt.center = false;
  auto fbatch = expect(dsp::stft_complex(buf, fopt), "stft_complex(nc)");
  auto fback = expect(dsp::istft(fbatch), "istft(nc)");
  auto istream = expect(dsp::IstftStream::create(512, 160, 512, dsp::WindowType::Hann, 16000),
                        "IstftStream::create");
  std::vector<float> samples;
  for (int f = 0; f < fbatch.n_frames; ++f) {
    if (auto st = istream.push(&fbatch.re_at(f, 0), &fbatch.im_at(f, 0), &samples);
        !st.ok()) {
      std::cerr << st.message() << "\n";
      return 1;
    }
  }
  if (auto st = istream.flush(&samples); !st.ok()) {
    std::cerr << st.message() << "\n";
    return 1;
  }
  double sdiff = 0.0;
  const std::size_t comparable = std::min(samples.size(),
                                          static_cast<std::size_t>(fback.num_frames()));
  for (std::size_t i = 0; i < comparable; ++i) {
    sdiff = std::max(sdiff, static_cast<double>(std::fabs(samples[i] - fback.data()[i])));
  }
  std::cout << "streaming istft vs batch: " << samples.size() << " samples, max diff = "
            << sdiff << "\n";

  // Per-channel transforms: stft()/stft_complex() mix a stereo signal down
  // to mono; stft_*_channels() keeps one spectrum per channel and
  // istft_channels() inverts them back to stereo.
  oa::AudioBuffer stereo(buf.num_frames(), oa::AudioFormat{16000, 2});
  for (int i = 0; i < buf.num_frames(); ++i) {
    stereo.data()[2 * i] = buf.data()[i];
    stereo.data()[2 * i + 1] = 0.3f * std::sin(2.f * 3.14159265f * 880.f * i / 16000.f);
  }
  auto per = expect(dsp::stft_complex_channels(stereo, opt), "stft_complex_channels");
  auto restored = expect(dsp::istft_channels(per), "istft_channels");
  auto downmixed = expect(dsp::stft(stereo, opt), "stft");
  auto left_mag = expect(dsp::stft_channels(stereo, opt), "stft_channels");
  double stereo_err = 0.0;
  for (int i = 512; i < restored.num_frames() - 512; ++i) {
    for (int c = 0; c < 2; ++c) {
      stereo_err = std::max(
          stereo_err, static_cast<double>(std::fabs(restored.data()[2 * i + c] -
                                                    stereo.data()[2 * i + c])));
    }
  }
  double downmix_diff = 0.0;
  for (std::size_t k = 0; k < downmixed.data.size(); ++k) {
    downmix_diff = std::max(downmix_diff, static_cast<double>(
                            std::fabs(downmixed.data[k] - left_mag[1].data[k])));
  }
  std::cout << "stereo: " << per.size() << " channels x " << per[0].n_frames
            << " frames, istft_channels max err = " << stereo_err
            << "; right channel differs from the downmix by up to " << downmix_diff << "\n";
  return 0;
}
