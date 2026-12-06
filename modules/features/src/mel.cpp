#include <oa/features/mel.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace oa {
namespace features {
namespace {

float hz_to_mel(float hz) { return 2595.f * std::log10(1.f + hz / 700.f); }
float mel_to_hz(float mel) { return 700.f * (std::pow(10.f, mel / 2595.f) - 1.f); }

std::vector<float> build_mel_filterbank(int n_mels, int n_fft, int sample_rate, float fmin,
                                        float fmax) {
  const int n_bins = n_fft / 2 + 1;
  if (fmax <= 0.f) {
    fmax = static_cast<float>(sample_rate) * 0.5f;
  }
  const float mel_min = hz_to_mel(fmin);
  const float mel_max = hz_to_mel(fmax);

  std::vector<float> mel_points(static_cast<std::size_t>(n_mels + 2));
  for (int i = 0; i < n_mels + 2; ++i) {
    const float m = mel_min + (mel_max - mel_min) * static_cast<float>(i) / static_cast<float>(n_mels + 1);
    mel_points[static_cast<std::size_t>(i)] = mel_to_hz(m);
  }

  std::vector<int> bins(static_cast<std::size_t>(n_mels + 2));
  for (int i = 0; i < n_mels + 2; ++i) {
    bins[static_cast<std::size_t>(i)] = static_cast<int>(std::floor(
        (n_fft + 1) * mel_points[static_cast<std::size_t>(i)] / static_cast<float>(sample_rate)));
    bins[static_cast<std::size_t>(i)] = std::min(std::max(bins[static_cast<std::size_t>(i)], 0), n_bins - 1);
  }

  std::vector<float> fb(static_cast<std::size_t>(n_mels) * n_bins, 0.f);
  for (int m = 0; m < n_mels; ++m) {
    const int left = bins[static_cast<std::size_t>(m)];
    const int center = bins[static_cast<std::size_t>(m + 1)];
    const int right = bins[static_cast<std::size_t>(m + 2)];
    for (int k = left; k < center; ++k) {
      if (center != left) {
        fb[static_cast<std::size_t>(m) * n_bins + k] =
            static_cast<float>(k - left) / static_cast<float>(center - left);
      }
    }
    for (int k = center; k < right; ++k) {
      if (right != center) {
        fb[static_cast<std::size_t>(m) * n_bins + k] =
            static_cast<float>(right - k) / static_cast<float>(right - center);
      }
    }
  }
  return fb;
}

}  // namespace

StatusOr<Spectrogram> melFromSpectrogram(const Spectrogram& spec, const MelOptions& opt) {
  if (spec.n_frames <= 0 || spec.n_bins <= 0 || spec.data.empty()) {
    return Status::error(StatusCode::InvalidArg, "mel: empty spectrogram");
  }
  if (opt.n_mels <= 0) {
    return Status::error(StatusCode::InvalidArg, "mel: bad n_mels");
  }

  const int n_fft = spec.n_fft > 0 ? spec.n_fft : (spec.n_bins - 1) * 2;
  const int expected_bins = n_fft / 2 + 1;
  if (spec.n_bins != expected_bins) {
    return Status::error(StatusCode::InvalidArg,
                         "mel: spectrogram n_bins does not match n_fft/2+1 filterbank width");
  }
  const int sr = spec.source_format.sample_rate > 0 ? spec.source_format.sample_rate : 16000;
  auto fb = build_mel_filterbank(opt.n_mels, n_fft, sr, opt.fmin, opt.fmax);
  const int n_bins = spec.n_bins;

  Spectrogram mel;
  mel.n_frames = spec.n_frames;
  mel.n_bins = opt.n_mels;
  mel.hop_length = spec.hop_length;
  mel.n_fft = n_fft;
  mel.source_format = spec.source_format;
  mel.data.assign(static_cast<std::size_t>(mel.n_frames) * mel.n_bins, 0.f);

  for (int t = 0; t < spec.n_frames; ++t) {
    for (int m = 0; m < opt.n_mels; ++m) {
      double acc = 0.0;
      for (int k = 0; k < n_bins; ++k) {
        float v = spec.at(t, k);
        if (opt.power) {
          v = v * v;
        }
        acc += static_cast<double>(v) * static_cast<double>(fb[static_cast<std::size_t>(m) * n_bins + k]);
      }
      float out = static_cast<float>(acc);
      if (opt.log_mel) {
        out = std::log(std::max(out, 1e-10f));
      }
      mel.at(t, m) = out;
    }
  }
  return mel;
}

StatusOr<Spectrogram> melSpectrogram(const AudioBuffer& input, const MelOptions& opt) {
  dsp::StftOptions stft_opt;
  stft_opt.n_fft = opt.n_fft;
  stft_opt.hop_length = opt.hop_length;
  auto spec = dsp::stft(input, stft_opt);
  if (!spec.ok()) {
    return spec.status();
  }
  return melFromSpectrogram(*spec, opt);
}

}  // namespace features
}  // namespace oa
