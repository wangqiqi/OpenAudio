// Whisper log-mel front end (S-1 split out of asr.cpp). Pure structural move:
// the constants, the Slaney mel filterbank and preprocessAudio are byte-for-byte
// the whisper path that used to live in the asr.cpp anonymous namespace, pinned
// numerically by oa_test_golden / oa_test_asr.

#include "whisper_frontend.hpp"

#include <oa/dsp/mono.hpp>
#include <oa/dsp/resample.hpp>
#include <oa/dsp/stft.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace oa {
namespace asr {
namespace {

// Whisper-specific front-end constants (only preprocessAudio and its mel
// filterbank read these).
constexpr int kSampleRate = 16000;
constexpr int kNfft = 400;
constexpr int kHopLength = 160;
constexpr int kWinLength = 400;
constexpr int kNmel = 80;
constexpr int kMaxTimeFrames = 3000;
constexpr int kMaxAudioSamples = kSampleRate * 30;

// ─────────────────────────────────────────────────────────────────────────────
// Slaney mel filterbank (whisper / HF transformers / librosa "slaney" scale)
// ─────────────────────────────────────────────────────────────────────────────
// The in-tree features::mel uses the HTK mel scale. Whisper was trained with the
// Slaney scale plus area (enorm) normalization, so we build that filterbank here
// to keep the encoder input in-distribution.

// Moore–Glasberg / Slaney mel scale: linear below 1 kHz, logarithmic above.
double hzToMelSlaney(double f) {
  constexpr double kMinLogHz = 1000.0;
  constexpr double kMinLogMel = 15.0;
  constexpr double kLogStep = 27.0 / std::log(6.4);
  if (f < kMinLogHz) return 3.0 * f / 200.0;
  return kMinLogMel + std::log(f / kMinLogHz) * kLogStep;
}

double melToHzSlaney(double m) {
  constexpr double kMinLogHz = 1000.0;
  constexpr double kMinLogMel = 15.0;
  constexpr double kLogStep = std::log(6.4) / 27.0;
  if (m < kMinLogMel) return 200.0 * m / 3.0;
  return kMinLogHz * std::exp(kLogStep * (m - kMinLogMel));
}

/// Dense [n_mels][n_bins] Slaney mel filterbank with area (enorm) normalization.
/// Bin k sits at sample_rate * k / n_fft Hz, matching the STFT bin centers.
std::vector<float> slaneyMelFilterbank(int n_mels, int n_fft, int sample_rate,
                                       double fmin, double fmax) {
  const int n_bins = n_fft / 2 + 1;
  const double mel_min = hzToMelSlaney(fmin);
  const double mel_max = hzToMelSlaney(fmax);

  std::vector<double> filter_freqs(static_cast<std::size_t>(n_mels + 2));
  for (int i = 0; i < n_mels + 2; ++i) {
    const double mel = mel_min + (mel_max - mel_min) * i / (n_mels + 1);
    filter_freqs[static_cast<std::size_t>(i)] = melToHzSlaney(mel);
  }

  std::vector<float> fb(static_cast<std::size_t>(n_mels) * n_bins, 0.0f);
  for (int m = 0; m < n_mels; ++m) {
    const double left = filter_freqs[static_cast<std::size_t>(m)];
    const double center = filter_freqs[static_cast<std::size_t>(m + 1)];
    const double right = filter_freqs[static_cast<std::size_t>(m + 2)];
    const double enorm = 2.0 / (right - left);
    for (int k = 0; k < n_bins; ++k) {
      const double f = static_cast<double>(sample_rate) * k / n_fft;
      const double down = (f - left) / (center - left);
      const double up = (right - f) / (right - center);
      const double tri = std::max(0.0, std::min(down, up));
      fb[static_cast<std::size_t>(m) * n_bins + k] = static_cast<float>(tri * enorm);
    }
  }
  return fb;
}

}  // namespace

// ─────────────────────────────────────────────────────────────────────────────
// Audio preprocessing
// ─────────────────────────────────────────────────────────────────────────────

StatusOr<dnn::Tensor> preprocessAudio(const AudioBuffer& audio, AudioBuffer* mono_out) {
  AudioBuffer resampled;
  if (audio.sample_rate() != kSampleRate) {
    auto rs = dsp::resample(audio, kSampleRate);
    if (!rs.ok()) return Status::error(StatusCode::InvalidArg, "asr: resample failed");
    resampled = std::move(rs.value());
  } else {
    resampled = audio.clone();
  }

  std::vector<float> mono_samples;
  if (resampled.num_channels() > 1) {
    mono_samples = dsp::mix_to_mono(resampled);
  } else {
    mono_samples.assign(resampled.data(), resampled.data() + resampled.num_samples());
  }

  // Hand the mono 16 kHz clip back to the caller when asked, so the energy-VAD
  // refinement can reuse it instead of resampling the same audio a second time
  // (S-14).
  if (mono_out != nullptr) {
    AudioFormat mono_fmt;
    mono_fmt.sample_rate = kSampleRate;
    mono_fmt.num_channels = 1;
    *mono_out = AudioBuffer(mono_samples.size(), mono_fmt);
    std::copy(mono_samples.begin(), mono_samples.end(), mono_out->data());
  }

  std::vector<float> padded(kMaxAudioSamples, 0.0f);
  int copy_len = std::min(static_cast<int>(mono_samples.size()), kMaxAudioSamples);
  std::copy(mono_samples.begin(), mono_samples.begin() + copy_len, padded.begin());

  AudioFormat fmt;
  fmt.sample_rate = kSampleRate;
  fmt.num_channels = 1;
  AudioBuffer audio_for_mel(kMaxAudioSamples, fmt);
  std::copy(padded.begin(), padded.end(), audio_for_mel.data());

  // Whisper log-mel: magnitude STFT -> Slaney mel filterbank -> log10 ->
  // dynamic-range clamp against the max -> (x + 4) / 4. This matches
  // openai-whisper / HF transformers (feature_extraction_whisper.py) so the ONNX
  // encoder sees in-distribution features. Center padding here is zero (dsp::stft);
  // whisper uses reflect, but the tail is silence and the head is a single frame,
  // so the transcript is unaffected (verified against a numpy + ORT reference).
  dsp::StftOptions stft_opt;
  stft_opt.n_fft = kNfft;
  stft_opt.hop_length = kHopLength;
  stft_opt.win_length = kWinLength;
  stft_opt.window = dsp::WindowType::Hann;
  stft_opt.center = true;
  auto spec = dsp::stft(audio_for_mel, stft_opt);
  if (!spec.ok()) {
    return Status::error(StatusCode::InvalidArg, "asr: stft failed: " + spec.status().message());
  }
  const auto& mag = spec.value();
  const int n_frames = mag.n_frames;  // 3001 for a 30 s input
  const int n_bins = mag.n_bins;      // n_fft / 2 + 1 = 201

  // Power spectrum (magnitude^2), computed once.
  std::vector<float> power(static_cast<std::size_t>(n_frames) * n_bins);
  for (int i = 0; i < n_frames * n_bins; ++i) {
    const float v = mag.data[static_cast<std::size_t>(i)];
    power[static_cast<std::size_t>(i)] = v * v;
  }

  // Slaney mel filterbank, [n_mels][n_bins].
  const std::vector<float> fb = slaneyMelFilterbank(kNmel, kNfft, kSampleRate, 0.0, 8000.0);

  // Log-mel, [n_mels][n_frames], floored at 1e-10 (log10 -> -10).
  std::vector<float> log_mel(static_cast<std::size_t>(kNmel) * n_frames, 0.0f);
  for (int t = 0; t < n_frames; ++t) {
    const float* prow = power.data() + static_cast<std::size_t>(t) * n_bins;
    for (int m = 0; m < kNmel; ++m) {
      const float* fbrow = fb.data() + static_cast<std::size_t>(m) * n_bins;
      double acc = 0.0;
      for (int k = 0; k < n_bins; ++k) {
        acc += static_cast<double>(fbrow[k]) * static_cast<double>(prow[k]);
      }
      log_mel[static_cast<std::size_t>(m) * n_frames + t] =
          static_cast<float>(std::log10(std::max(acc, 1e-10)));
    }
  }

  // Dynamic-range clamp against the max over the frames we keep, then (x+4)/4.
  // The final STFT frame is dropped (whisper emits L/hop frames, not L/hop+1).
  const int keep_frames = std::min(n_frames - 1, kMaxTimeFrames);
  float log_max = -std::numeric_limits<float>::max();
  for (int t = 0; t < keep_frames; ++t) {
    for (int m = 0; m < kNmel; ++m) {
      log_max = std::max(log_max, log_mel[static_cast<std::size_t>(m) * n_frames + t]);
    }
  }
  const float log_floor = log_max - 8.0f;

  dnn::Tensor tensor;
  tensor.type = dnn::DataType::Float32;
  tensor.shape = {1, kNmel, kMaxTimeFrames};
  tensor.data.assign(static_cast<std::size_t>(kNmel) * kMaxTimeFrames, 0.0f);
  for (int t = 0; t < keep_frames; ++t) {
    for (int m = 0; m < kNmel; ++m) {
      float v = std::max(log_mel[static_cast<std::size_t>(m) * n_frames + t], log_floor);
      v = (v + 4.0f) / 4.0f;
      tensor.data[static_cast<std::size_t>(m) * kMaxTimeFrames + t] = v;
    }
  }

  return tensor;
}

}  // namespace asr
}  // namespace oa
