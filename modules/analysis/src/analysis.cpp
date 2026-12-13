#include <oa/analysis/analysis.hpp>

#include <oa/dsp/acf.hpp>
#include <oa/dsp/mono.hpp>

#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace oa {
namespace analysis {
namespace {

float frame_rms(const float* x, int n) {
  double e = 0.0;
  for (int i = 0; i < n; ++i) {
    e += static_cast<double>(x[i]) * x[i];
  }
  return static_cast<float>(std::sqrt(e / std::max(1, n)));
}

float frame_zcr(const float* x, int n) {
  if (n < 2) {
    return 0.f;
  }
  int crossings = 0;
  for (int i = 1; i < n; ++i) {
    if ((x[i - 1] >= 0.f && x[i] < 0.f) || (x[i - 1] < 0.f && x[i] >= 0.f)) {
      ++crossings;
    }
  }
  return static_cast<float>(crossings) / static_cast<float>(n - 1);
}

}  // namespace

StatusOr<VadResult> vadEnergy(const AudioBuffer& input, const VadOptions& opt) {
  if (input.empty() || opt.frame_length <= 0 || opt.hop_length <= 0) {
    return Status::error(StatusCode::InvalidArg, "vadEnergy: bad args");
  }
  const int n = input.num_frames();
  if (n < opt.frame_length) {
    return Status::error(StatusCode::InvalidArg, "vadEnergy: too short");
  }

  std::vector<float> mono = dsp::mix_to_mono(input);
  const int n_frames = 1 + (n - opt.frame_length) / opt.hop_length;

  VadResult out;
  out.hop_length = opt.hop_length;
  out.frame_length = opt.frame_length;
  out.sample_rate = input.sample_rate();
  out.speech.assign(static_cast<std::size_t>(n_frames), false);
  out.energy.assign(static_cast<std::size_t>(n_frames), 0.f);
  out.zcr.assign(static_cast<std::size_t>(n_frames), 0.f);

  float emax = 0.f;
  oa::parallel_for(0, n_frames, 32, [&](int fb, int fe) {
    for (int f = fb; f < fe; ++f) {
      const float* frame = mono.data() + static_cast<std::size_t>(f * opt.hop_length);
      out.energy[static_cast<std::size_t>(f)] = frame_rms(frame, opt.frame_length);
      out.zcr[static_cast<std::size_t>(f)] = frame_zcr(frame, opt.frame_length);
    }
  });
  for (int f = 0; f < n_frames; ++f) {
    emax = std::max(emax, out.energy[static_cast<std::size_t>(f)]);
  }

  float thr = opt.energy_threshold;
  if (opt.adaptive) {
    thr = std::max(opt.energy_threshold, emax * opt.adaptive_percentile);
  }

  for (int f = 0; f < n_frames; ++f) {
    bool speech = out.energy[static_cast<std::size_t>(f)] >= thr;
    if (opt.use_zcr && speech && out.zcr[static_cast<std::size_t>(f)] > opt.zcr_max) {
      // Very high ZCR with borderline energy → likely noise; keep if strong energy.
      if (out.energy[static_cast<std::size_t>(f)] < thr * 2.f) {
        speech = false;
      }
    }
    out.speech[static_cast<std::size_t>(f)] = speech;
  }
  return out;
}

std::vector<TimeSegment> speechSegments(const VadResult& vad, int min_speech_frames, int pad_frames) {
  return internal::segments_from_mask(vad.speech, min_speech_frames, pad_frames, vad.hop_length,
                                      vad.frame_length, vad.sample_rate);
}

std::vector<double> energyValleys(const VadResult& vad, TimeSegment range, const ValleyOptions& opt) {
  std::vector<double> out;
  if (vad.energy.empty() || vad.hop_length <= 0 || vad.sample_rate <= 0) {
    return out;
  }
  if (!(range.end_sec > range.start_sec)) {
    return out;
  }
  const double hop_sec = static_cast<double>(vad.hop_length) / static_cast<double>(vad.sample_rate);
  const int n = static_cast<int>(vad.energy.size());
  // Frames whose start time falls inside the range: [f0, f1).
  auto to_frame = [hop_sec](double sec) {
    return static_cast<int>(std::lround(sec / hop_sec));
  };
  int f0 = std::clamp(to_frame(range.start_sec), 0, n);
  int f1 = std::clamp(to_frame(range.end_sec), 0, n);
  if (f1 - f0 < 3) {
    return out;  // need neighbours on both sides for a minimum
  }
  const int count = f1 - f0;

  // Mean frame energy over the range sets the depth threshold.
  double mean = 0.0;
  for (int i = f0; i < f1; ++i) {
    mean += vad.energy[static_cast<std::size_t>(i)];
  }
  mean /= count;
  const float threshold = static_cast<float>(mean) * opt.depth_ratio;

  // Moving-average smoothing (window centred on each frame, clamped to the range).
  int w = std::clamp(opt.smooth_frames, 1, count);
  std::vector<float> s(static_cast<std::size_t>(count), 0.f);
  const int half = w / 2;
  for (int i = 0; i < count; ++i) {
    const int lo = std::max(0, i - half);
    const int hi = std::min(count - 1, i + half);
    float acc = 0.f;
    for (int k = lo; k <= hi; ++k) {
      acc += vad.energy[static_cast<std::size_t>(f0 + k)];
    }
    s[static_cast<std::size_t>(i)] = acc / static_cast<float>(hi - lo + 1);
  }

  // Candidates: interior smoothed local minima (strict left, non-strict right so
  // a flat dip yields its first frame) below the depth threshold.
  struct Cand {
    double t;
    float e;
  };
  std::vector<Cand> cands;
  for (int i = 1; i + 1 < count; ++i) {
    const float e = s[static_cast<std::size_t>(i)];
    if (e < s[static_cast<std::size_t>(i) - 1] && e <= s[static_cast<std::size_t>(i) + 1] &&
        e < threshold) {
      cands.push_back(Cand{(f0 + i) * hop_sec, e});
    }
  }
  if (cands.empty()) {
    return out;
  }

  // Greedy thinning: deepest (lowest energy) first, keep if far enough from
  // every kept valley; then cap to the deepest max_valleys.
  std::stable_sort(cands.begin(), cands.end(),
                   [](const Cand& a, const Cand& b) { return a.e < b.e; });
  std::vector<Cand> kept;
  for (const auto& c : cands) {
    bool ok = true;
    for (const auto& k : kept) {
      if (std::fabs(c.t - k.t) < opt.min_separation_sec) {
        ok = false;
        break;
      }
    }
    if (ok) {
      kept.push_back(c);
    }
  }
  if (kept.size() > opt.max_valleys) {
    std::stable_sort(kept.begin(), kept.end(),
                     [](const Cand& a, const Cand& b) { return a.e < b.e; });
    kept.resize(opt.max_valleys);
  }
  std::sort(kept.begin(), kept.end(), [](const Cand& a, const Cand& b) { return a.t < b.t; });
  out.reserve(kept.size());
  for (const auto& c : kept) {
    out.push_back(c.t);
  }
  return out;
}

std::vector<TimeSegment> speechSegments(const SpectralVadResult& vad, int min_speech_frames,
                                        int pad_frames) {
  return internal::segments_from_mask(vad.speech, min_speech_frames, pad_frames, vad.hop_length,
                                      vad.frame_length, vad.sample_rate);
}

StatusOr<PitchResult> pitchF0(const AudioBuffer& input, const PitchOptions& opt) {
  if (input.empty() || opt.frame_length <= 0 || opt.hop_length <= 0) {
    return Status::error(StatusCode::InvalidArg, "pitchF0: bad args");
  }
  if (opt.fmin <= 0.f || opt.fmax <= opt.fmin) {
    return Status::error(StatusCode::InvalidArg, "pitchF0: bad fmin/fmax");
  }
  const int sr = input.sample_rate();
  const int n = input.num_frames();
  if (n < opt.frame_length) {
    return Status::error(StatusCode::InvalidArg, "pitchF0: too short");
  }

  const int min_lag = std::max(2, static_cast<int>(std::floor(sr / opt.fmax)));
  const int max_lag = std::min(opt.frame_length - 1, static_cast<int>(std::ceil(sr / opt.fmin)));
  if (max_lag <= min_lag) {
    return Status::error(StatusCode::InvalidArg, "pitchF0: lag range empty");
  }

  std::vector<float> mono = dsp::mix_to_mono(input);
  // Remove DC
  double mean = 0.0;
  for (float v : mono) {
    mean += v;
  }
  mean /= static_cast<double>(mono.size());
  for (float& v : mono) {
    v = static_cast<float>(v - mean);
  }

  const int n_frames = 1 + (n - opt.frame_length) / opt.hop_length;
  PitchResult out;
  out.hop_length = opt.hop_length;
  out.frame_length = opt.frame_length;
  out.sample_rate = sr;
  out.f0_hz.assign(static_cast<std::size_t>(n_frames), 0.f);
  out.clarity.assign(static_cast<std::size_t>(n_frames), 0.f);

  std::vector<float> window(static_cast<std::size_t>(opt.frame_length));
  for (int i = 0; i < opt.frame_length; ++i) {
    window[static_cast<std::size_t>(i)] =
        0.5f - 0.5f * std::cos(2.f * 3.14159265f * static_cast<float>(i) /
                               static_cast<float>(opt.frame_length - 1));
  }

  // Per-frame state lives in thread-local storage so frames can be processed
  // in parallel; the ACF itself runs on dsp's zero-padded FFT via
  // real_autocorrelation (exact, no circular wraparound by construction).
  const int frame_len = opt.frame_length;
  oa::parallel_for(0, n_frames, 1, [&](int fb, int fe) {
    static thread_local std::vector<float> tframe;
    static thread_local std::vector<double> tprefix;
    static thread_local std::vector<double> tacf;
    static thread_local std::vector<double> tcorr;
    tframe.resize(static_cast<std::size_t>(frame_len));
    tprefix.resize(static_cast<std::size_t>(frame_len) + 1);
    tcorr.resize(static_cast<std::size_t>(max_lag - min_lag + 1));

    for (int f = fb; f < fe; ++f) {
      const float* src = mono.data() + static_cast<std::size_t>(f * opt.hop_length);
      tprefix[0] = 0.0;
      for (int i = 0; i < frame_len; ++i) {
        tframe[static_cast<std::size_t>(i)] = src[i] * window[static_cast<std::size_t>(i)];
        tprefix[static_cast<std::size_t>(i) + 1] =
            tprefix[static_cast<std::size_t>(i)] +
            static_cast<double>(tframe[static_cast<std::size_t>(i)]) *
                tframe[static_cast<std::size_t>(i)];
      }
      const double energy = tprefix[static_cast<std::size_t>(frame_len)];
      if (energy < 1e-12) {
        continue;
      }

      tacf.resize(static_cast<std::size_t>(max_lag + 1));
      dsp::real_autocorrelation(tframe.data(), frame_len, max_lag, tacf.data());

      int best_lag = min_lag;
      double best_corr = -1.0;
      for (int lag = min_lag; lag <= max_lag; ++lag) {
        const double num = tacf[static_cast<std::size_t>(lag)];
        const double d1 = tprefix[static_cast<std::size_t>(frame_len - lag)];
        const double d2 = energy - tprefix[static_cast<std::size_t>(lag)];
        const double den = std::sqrt(d1 * d2) + 1e-12;
        const double corr = num / den;
        tcorr[static_cast<std::size_t>(lag - min_lag)] = corr;
        if (corr > best_corr) {
          best_corr = corr;
          best_lag = lag;
        }
      }

      // Parabolic interpolation around peak for sub-sample lag
      double lag_f = static_cast<double>(best_lag);
      if (best_lag > min_lag && best_lag < max_lag) {
        const double c0 = tcorr[static_cast<std::size_t>(best_lag - 1 - min_lag)];
        const double c1 = best_corr;
        const double c2 = tcorr[static_cast<std::size_t>(best_lag + 1 - min_lag)];
        const double denom = (c0 - 2.0 * c1 + c2);
        if (std::fabs(denom) > 1e-12) {
          const double delta = 0.5 * (c0 - c2) / denom;
          if (delta > -1.0 && delta < 1.0) {
            lag_f += delta;
          }
        }
      }

      const float clarity = static_cast<float>(std::max(0.0, std::min(1.0, best_corr)));
      out.clarity[static_cast<std::size_t>(f)] = clarity;
      if (clarity >= opt.clarity_threshold) {
        out.f0_hz[static_cast<std::size_t>(f)] = static_cast<float>(sr / lag_f);
      }
    }
  });
  return out;
}

}  // namespace analysis
}  // namespace oa
