#include <oa/analysis/analysis.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace oa {
namespace analysis {
namespace {

std::vector<float> to_mono(const AudioBuffer& input) {
  const int ch = input.num_channels();
  const int n = input.num_frames();
  std::vector<float> mono(static_cast<std::size_t>(n), 0.f);
  const float* in = input.data();
  for (int i = 0; i < n; ++i) {
    float s = 0.f;
    for (int c = 0; c < ch; ++c) {
      s += in[i * ch + c];
    }
    mono[static_cast<std::size_t>(i)] = s / static_cast<float>(ch);
  }
  return mono;
}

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

  auto mono = to_mono(input);
  const int n_frames = 1 + (n - opt.frame_length) / opt.hop_length;

  VadResult out;
  out.hop_length = opt.hop_length;
  out.frame_length = opt.frame_length;
  out.sample_rate = input.sample_rate();
  out.speech.assign(static_cast<std::size_t>(n_frames), false);
  out.energy.assign(static_cast<std::size_t>(n_frames), 0.f);
  out.zcr.assign(static_cast<std::size_t>(n_frames), 0.f);

  float emax = 0.f;
  for (int f = 0; f < n_frames; ++f) {
    const float* frame = mono.data() + static_cast<std::size_t>(f * opt.hop_length);
    out.energy[static_cast<std::size_t>(f)] = frame_rms(frame, opt.frame_length);
    out.zcr[static_cast<std::size_t>(f)] = frame_zcr(frame, opt.frame_length);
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
  std::vector<TimeSegment> segs;
  if (vad.speech.empty() || vad.hop_length <= 0 || vad.sample_rate <= 0) {
    return segs;
  }
  const double hop_sec = static_cast<double>(vad.hop_length) / static_cast<double>(vad.sample_rate);
  const int n = static_cast<int>(vad.speech.size());

  int i = 0;
  while (i < n) {
    while (i < n && !vad.speech[static_cast<std::size_t>(i)]) {
      ++i;
    }
    if (i >= n) {
      break;
    }
    int start = i;
    while (i < n && vad.speech[static_cast<std::size_t>(i)]) {
      ++i;
    }
    int end = i;  // exclusive
    if (end - start < min_speech_frames) {
      continue;
    }
    start = std::max(0, start - pad_frames);
    end = std::min(n, end + pad_frames);
    TimeSegment seg;
    seg.start_sec = start * hop_sec;
    seg.end_sec = end * hop_sec +
                  static_cast<double>(vad.frame_length) / static_cast<double>(vad.sample_rate);
    segs.push_back(seg);
  }
  return segs;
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

  auto mono = to_mono(input);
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

  for (int f = 0; f < n_frames; ++f) {
    const float* src = mono.data() + static_cast<std::size_t>(f * opt.hop_length);
    std::vector<float> frame(static_cast<std::size_t>(opt.frame_length));
    double energy = 0.0;
    for (int i = 0; i < opt.frame_length; ++i) {
      frame[static_cast<std::size_t>(i)] = src[i] * window[static_cast<std::size_t>(i)];
      energy += frame[static_cast<std::size_t>(i)] * frame[static_cast<std::size_t>(i)];
    }
    if (energy < 1e-12) {
      continue;
    }

    int best_lag = min_lag;
    double best_corr = -1.0;
    for (int lag = min_lag; lag <= max_lag; ++lag) {
      double num = 0.0;
      double d1 = 0.0;
      double d2 = 0.0;
      const int count = opt.frame_length - lag;
      for (int i = 0; i < count; ++i) {
        const double a = frame[static_cast<std::size_t>(i)];
        const double b = frame[static_cast<std::size_t>(i + lag)];
        num += a * b;
        d1 += a * a;
        d2 += b * b;
      }
      const double den = std::sqrt(d1 * d2) + 1e-12;
      const double corr = num / den;
      if (corr > best_corr) {
        best_corr = corr;
        best_lag = lag;
      }
    }

    // Parabolic interpolation around peak for sub-sample lag
    double lag_f = static_cast<double>(best_lag);
    if (best_lag > min_lag && best_lag < max_lag) {
      auto corr_at = [&](int lag) {
        double num = 0.0, d1 = 0.0, d2 = 0.0;
        const int count = opt.frame_length - lag;
        for (int i = 0; i < count; ++i) {
          const double a = frame[static_cast<std::size_t>(i)];
          const double b = frame[static_cast<std::size_t>(i + lag)];
          num += a * b;
          d1 += a * a;
          d2 += b * b;
        }
        return num / (std::sqrt(d1 * d2) + 1e-12);
      };
      const double c0 = corr_at(best_lag - 1);
      const double c1 = best_corr;
      const double c2 = corr_at(best_lag + 1);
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
  return out;
}

}  // namespace analysis
}  // namespace oa
