#include <oa/analysis/analysis.hpp>

#include <oa/core/parallel.hpp>
#include <oa/dsp/acf.hpp>
#include <oa/dsp/mono.hpp>
#include <oa/dsp/stft.hpp>
#include <oa/features/mel.hpp>
#include <oa/features/spectral.hpp>

#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace oa {
namespace analysis {

StatusOr<SpectralVadResult> vadSpectral(const AudioBuffer& input,
                                        const SpectralVadOptions& opt) {
  if (input.empty() || opt.n_fft <= 0 || opt.hop_length <= 0) {
    return Status::error(StatusCode::InvalidArg, "vadSpectral: bad args");
  }
  if (input.num_frames() < opt.n_fft) {
    return Status::error(StatusCode::InvalidArg, "vadSpectral: too short");
  }
  if (!(opt.noise_percentile >= 0.f && opt.noise_percentile < 1.f) || opt.hangover_frames < 0) {
    return Status::error(StatusCode::InvalidArg, "vadSpectral: bad options");
  }
  const int sr = input.sample_rate();
  // Lags are capped at half the window so every estimate keeps >= 50% overlap.
  const int min_lag = std::max(2, static_cast<int>(std::floor(sr / opt.fmax)));
  const int max_lag = std::min(opt.n_fft / 2, static_cast<int>(std::ceil(sr / opt.fmin)));
  if (!(opt.fmin > 0.f) || max_lag <= min_lag) {
    return Status::error(StatusCode::InvalidArg, "vadSpectral: periodicity lag range empty");
  }

  const std::vector<float> mono = dsp::mix_to_mono(input);
  const int n_frames =
      1 + (static_cast<int>(mono.size()) - opt.n_fft) / opt.hop_length;
  SpectralVadResult out;
  out.level_db.assign(static_cast<std::size_t>(n_frames), 0.f);
  out.periodicity.assign(static_cast<std::size_t>(n_frames), 0.f);
  out.hop_length = opt.hop_length;
  out.frame_length = opt.n_fft;
  out.sample_rate = sr;

  // Per-frame level and normalized autocorrelation peak (the power spectrum
  // read back through a zero-padded FFT). Frames are independent and keep
  // their state in thread-local storage, so they run in parallel.
  const int frame_len = opt.n_fft;
  oa::parallel_for(0, n_frames, 16, [&](int fb, int fe) {
    static thread_local std::vector<double> prefix;
    static thread_local std::vector<double> acf;
    prefix.assign(static_cast<std::size_t>(frame_len) + 1, 0.0);
    acf.resize(static_cast<std::size_t>(max_lag) + 1);
    for (int f = fb; f < fe; ++f) {
      const float* x = mono.data() + static_cast<std::size_t>(f * opt.hop_length);
      for (int i = 0; i < frame_len; ++i) {
        prefix[static_cast<std::size_t>(i) + 1] =
            prefix[static_cast<std::size_t>(i)] + static_cast<double>(x[i]) * x[i];
      }
      const double energy = prefix[static_cast<std::size_t>(frame_len)];
      out.level_db[static_cast<std::size_t>(f)] =
          static_cast<float>(10.0 * std::log10(energy / frame_len + 1e-20));
      if (energy <= 1e-16) {
        continue;
      }
      dsp::real_autocorrelation(x, frame_len, max_lag, acf.data());
      double best = -1.0;
      for (int lag = min_lag; lag <= max_lag; ++lag) {
        const double before = prefix[static_cast<std::size_t>(frame_len - lag)];
        const double after = energy - prefix[static_cast<std::size_t>(lag)];
        best = std::max(best, acf[static_cast<std::size_t>(lag)] /
                                  (std::sqrt(before * after) + 1e-12));
      }
      out.periodicity[static_cast<std::size_t>(f)] = static_cast<float>(std::min(1.0, best));
    }
  });

  out.noise_db = static_cast<float>(internal::quantile(out.level_db, opt.noise_percentile));
  std::vector<bool> raw(static_cast<std::size_t>(n_frames), false);
  for (int f = 0; f < n_frames; ++f) {
    const float above = out.level_db[static_cast<std::size_t>(f)] - out.noise_db;
    raw[static_cast<std::size_t>(f)] =
        above > opt.level_threshold_db &&
        (out.periodicity[static_cast<std::size_t>(f)] > opt.periodicity_min ||
         above > opt.strong_level_db);
  }

  // Hangover: a frame is speech when any raw decision lies within
  // hangover_frames of it (running window sum, O(n)).
  out.speech.assign(static_cast<std::size_t>(n_frames), false);
  const int h = opt.hangover_frames;
  int in_window = 0;
  for (int i = 0; i < std::min(h, n_frames); ++i) {
    in_window += raw[static_cast<std::size_t>(i)] ? 1 : 0;
  }
  for (int f = 0; f < n_frames; ++f) {
    if (f + h < n_frames) {
      in_window += raw[static_cast<std::size_t>(f + h)] ? 1 : 0;
    }
    out.speech[static_cast<std::size_t>(f)] = in_window > 0;
    if (f - h >= 0) {
      in_window -= raw[static_cast<std::size_t>(f - h)] ? 1 : 0;
    }
  }
  return out;
}

StatusOr<std::vector<double>> detectOnsets(const AudioBuffer& input, const OnsetOptions& opt) {
  if (input.empty() || opt.n_fft <= 0 || opt.hop_length <= 0) {
    return Status::error(StatusCode::InvalidArg, "detectOnsets: bad args");
  }
  if (input.num_frames() < opt.n_fft) {
    return Status::error(StatusCode::InvalidArg, "detectOnsets: too short");
  }
  if (opt.delta < 0.f || opt.pre_max < 0 || opt.post_max < 0 || opt.pre_avg < 0 ||
      opt.post_avg < 0 || opt.wait < 1) {
    return Status::error(StatusCode::InvalidArg, "detectOnsets: bad options");
  }

  dsp::StftOptions sopt;
  sopt.n_fft = opt.n_fft;
  sopt.hop_length = opt.hop_length;
  // Centered frames: the first and last onsets are seen by a full window too.
  sopt.center = true;
  auto spec = dsp::stft(input, sopt);
  if (!spec.ok()) {
    return spec.status();
  }

  // Onset function: mean rise per mel band, in dB, of the log-power mel
  // spectrogram. Pooling into mel bands matters — each partial lands in the
  // same band as its own window sidelobes, so a steady tone reads as steady
  // (on raw bins the two interfere and a pure tone flickers). Levels are dB
  // referenced to the loudest band of the whole map and floored top_db below
  // it, so the scale does not depend on the input gain.
  features::MelOptions mopt;
  mopt.n_fft = opt.n_fft;
  mopt.n_mels = opt.n_mels;
  mopt.power = true;
  mopt.log_mel = false;
  auto mel = features::melFromSpectrogram(*spec, mopt);
  if (!mel.ok()) {
    return mel.status();
  }

  // Total band power per frame, before it is turned into dB.
  std::vector<double> level_db(static_cast<std::size_t>(mel->n_frames), 0.0);
  for (int t = 0; t < mel->n_frames; ++t) {
    const float* row = mel->ptr() + static_cast<std::size_t>(t) * mel->n_bins;
    double sum = 0.0;
    for (int k = 0; k < mel->n_bins; ++k) {
      sum += row[k];
    }
    level_db[static_cast<std::size_t>(t)] = 10.0 * std::log10(std::max(sum, 1e-20));
  }
  auto db = features::power_to_db(*mel);
  if (!db.ok()) {
    return db.status();
  }
  const int n_frames = db->n_frames;
  const int n_bands = db->n_bins;

  std::vector<float> flux(static_cast<std::size_t>(n_frames), 0.f);
  for (int t = 1; t < n_frames; ++t) {
    // An onset adds energy: only a frame whose total level rises can carry
    // one. A falling level merely reshapes the spectrum — a decay, or the
    // window-truncated last frames of a file that ends in sound, whose
    // widened main lobe lifts every band — and must not read as an onset.
    if (level_db[static_cast<std::size_t>(t)] <= level_db[static_cast<std::size_t>(t - 1)]) {
      continue;
    }
    const float* cur = db->ptr() + static_cast<std::size_t>(t) * n_bands;
    const float* prev = cur - n_bands;
    double sum = 0.0;
    for (int k = 0; k < n_bands; ++k) {
      sum += std::max(0.f, cur[k] - prev[k]);
    }
    flux[static_cast<std::size_t>(t)] = static_cast<float>(sum / n_bands);
  }

  std::vector<double> onsets;
  // The flux peaks in the first frame a transient enters, so the onset lies
  // within the hop before that frame's right edge.
  const double sec_per_sample = 1.0 / static_cast<double>(input.sample_rate());
  const double edge_offset = 0.5 * opt.n_fft * sec_per_sample;
  int last = -opt.wait;  // frame of the previous onset (none yet)
  for (int t = 0; t < n_frames; ++t) {
    const int lo = std::max(0, t - opt.pre_max);
    const int hi = std::min(n_frames - 1, t + opt.post_max);
    bool is_peak = true;
    for (int j = lo; j <= hi; ++j) {
      if (flux[static_cast<std::size_t>(j)] > flux[static_cast<std::size_t>(t)]) {
        is_peak = false;
        break;
      }
    }
    if (!is_peak) {
      continue;
    }
    // Adaptive threshold: the mean flux around the candidate plus delta.
    double mean = 0.0;
    int count = 0;
    for (int j = std::max(0, t - opt.pre_avg); j <= std::min(n_frames - 1, t + opt.post_avg);
         ++j) {
      mean += flux[static_cast<std::size_t>(j)];
      ++count;
    }
    if (flux[static_cast<std::size_t>(t)] < mean / count + opt.delta) {
      continue;
    }
    if (t - last < opt.wait) {
      continue;  // shoulder of the previous onset
    }
    onsets.push_back(t * opt.hop_length * sec_per_sample + edge_offset);
    last = t;
  }
  return onsets;
}

}  // namespace analysis
}  // namespace oa
