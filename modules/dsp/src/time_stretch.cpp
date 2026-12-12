#include <oa/dsp/time_stretch.hpp>

#include <oa/core/parallel.hpp>
#include <oa/dsp/resample.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace oa {
namespace dsp {
namespace {

constexpr double kMinRate = 1.0 / 8.0;
constexpr double kMaxRate = 8.0;
constexpr double kTwoPi = 6.283185307179586476925286766559;

// Sample (frame i, channel c) with zero padding outside the buffer.
inline float at(const AudioBuffer& in, long i, int c) {
  return i >= 0 && i < in.num_frames()
             ? in.data()[static_cast<std::size_t>(i) * in.num_channels() + c]
             : 0.f;
}

// Mean energy of `len` frames starting at `start` (zero outside the input).
double block_energy(const AudioBuffer& in, long start, long len) {
  if (len <= 0) {
    return 0.0;
  }
  const int ch = in.num_channels();
  double sum = 0.0;
  for (long i = start; i < start + len; ++i) {
    for (int c = 0; c < ch; ++c) {
      const double v = at(in, i, c);
      sum += v * v;
    }
  }
  return sum / (static_cast<double>(len) * ch);
}

// A transient if the window's energy jumps an order of magnitude over the
// preceding window of the same length. WSOLA must not slide these: the
// correlation search happily trades a click's position for smoother pitch,
// which reads as a smeared attack.
bool has_transient(const AudioBuffer& in, long start, int len) {
  const double after = block_energy(in, start, len);
  const double before = block_energy(in, start - len, len);
  return after > 9.0 * before + 1e-6 && after > 1e-3;
}

// Normalized cross-correlation between the natural continuation of the
// previous segment (starting at `natural`, `overlap` frames long) and the
// candidate segment at `p`, summed over channels.
double similarity(const AudioBuffer& in, long natural, long p, int overlap,
                  double natural_energy) {
  const int ch = in.num_channels();
  double num = 0.0;
  double energy = 0.0;
  for (int c = 0; c < ch; ++c) {
    for (int i = 0; i < overlap; ++i) {
      const double b = at(in, p + i, c);
      num += at(in, natural + i, c) * b;
      energy += b * b;
    }
  }
  return num / (std::sqrt(natural_energy * energy) + 1e-12);
}

Status check(const AudioBuffer& input, double rate, const TimeStretchOptions& opt, int& frame,
             int& hop, int& tolerance) {
  if (input.empty()) {
    return Status::error(StatusCode::InvalidArg, "time_stretch: empty input");
  }
  if (!std::isfinite(rate) || rate < kMinRate || rate > kMaxRate) {
    return Status::error(StatusCode::InvalidArg, "time_stretch: rate out of [1/8, 8]");
  }
  // ~32 ms, a power of two so the default hop and tolerance are exact.
  int n = opt.frame_length;
  if (n <= 0) {
    n = 4;
    while (n < input.sample_rate() / 31.25) {
      n <<= 1;
    }
  }
  const int h = opt.hop_length > 0 ? opt.hop_length : n / 2;
  const int t = opt.tolerance > 0 ? opt.tolerance : n / 2;
  if (n < 4 || h <= 0 || h > n || t <= 0) {
    return Status::error(StatusCode::InvalidArg, "time_stretch: bad frame/hop/tolerance");
  }
  frame = n;
  hop = h;
  tolerance = t;
  return Status::OK();
}

}  // namespace

StatusOr<AudioBuffer> time_stretch(const AudioBuffer& input, double rate,
                                   const TimeStretchOptions& opt) {
  int frame = 0;
  int hop = 0;
  int tolerance = 0;
  if (Status st = check(input, rate, opt, frame, hop, tolerance); !st.ok()) {
    return st;
  }
  const int n = input.num_frames();
  const int ch = input.num_channels();
  const int n_out = std::max(1, static_cast<int>(std::lround(n / rate)));
  AudioBuffer out(n_out, input.format());
  if (n_out == n && rate == 1.0) {
    std::copy(input.data(), input.data() + input.num_samples(), out.data());
    return out;
  }

  // Periodic Hann: two of them at the default 50% overlap sum to exactly 1,
  // so the untouched regions keep their level.
  std::vector<float> win(static_cast<std::size_t>(frame));
  for (int i = 0; i < frame; ++i) {
    win[static_cast<std::size_t>(i)] =
        static_cast<float>(0.5 - 0.5 * std::cos(kTwoPi * i / frame));
  }
  const int overlap = frame - hop;
  const std::size_t ylen = static_cast<std::size_t>(n_out) + frame;  // frames start < n_out
  std::vector<float> y(ylen * ch, 0.f);
  std::vector<float> grid(ylen, 0.f);
  std::vector<double> scores;

  long p = 0;  // input position of the current segment
  for (long k = 0; k * hop < n_out; ++k) {
    const long out_pos = k * hop;
    const int len = static_cast<int>(std::min<long>(frame, static_cast<long>(ylen) - out_pos));
    for (int i = 0; i < len; ++i) {
      const float w = win[static_cast<std::size_t>(i)];
      grid[static_cast<std::size_t>(out_pos + i)] += w;
      for (int c = 0; c < ch; ++c) {
        y[(static_cast<std::size_t>(out_pos + i)) * ch + c] += w * at(input, p + i, c);
      }
    }

    // Next segment: the natural continuation sits at p + hop; the rate asks
    // for the segment near `target`. Search +-tolerance around it for the
    // one that continues the previous segment most faithfully (all channels
    // together, so they keep one shared timing). Candidates are scored in
    // parallel; ties keep the natural continuation.
    const long natural = p + hop;
    const double target = static_cast<double>(k + 1) * rate * hop;
    // Slow-down keeps attacks where they naturally fall: the search would
    // otherwise trade a transient's position for smoother pitch — and at
    // slow rates it re-covers the same transient region, duplicating the
    // attack (SPRINT-01: 0.25x repetition). The lock therefore covers the
    // whole slow-down side, not just 0.5-1x. (Speed-up protects attacks
    // with transient-aware window switching below instead.)
    if (rate < 1.0 && has_transient(input, natural, hop)) {
      p = natural;
      continue;
    }
    const long lo = std::max(0L, std::lround(target - tolerance));
    const long hi = std::min<long>(std::lround(target + tolerance), n);
    long best = std::min<long>(std::max<long>(std::lround(target), 0), n);
    if (overlap > 0 && hi > lo) {
      double natural_energy = 0.0;
      for (int c = 0; c < ch; ++c) {
        for (int i = 0; i < overlap; ++i) {
          const double a = at(input, natural + i, c);
          natural_energy += a * a;
        }
      }
      const long count = hi - lo + 1;
      scores.assign(static_cast<std::size_t>(count), 0.0);
      oa::parallel_for(0, static_cast<int>(count), 16, [&](int jb, int je) {
        for (int j = jb; j < je; ++j) {
          scores[static_cast<std::size_t>(j)] =
              similarity(input, natural, lo + j, overlap, natural_energy);
        }
      });
      // `best` may sit outside [lo, hi] when the input is shorter than one
      // search window; then any scored candidate beats it.
      double best_score = (best >= lo && best <= hi)
                              ? scores[static_cast<std::size_t>(best - lo)]
                              : -std::numeric_limits<double>::infinity();
      for (long j = 0; j < count; ++j) {
        if (scores[static_cast<std::size_t>(j)] > best_score) {
          best_score = scores[static_cast<std::size_t>(j)];
          best = lo + j;
        }
      }
    }
    // Transient-aware window switching (speed-up side, SPRINT-01): here the
    // analysis windows tile with little or no overlap, so an attack landing
    // near a window edge is attenuated by the Hann taper — or lost outright
    // where the taper reaches zero. Slide the chosen window by whole hops
    // (within the search range) until the next attack sits in the middle of
    // the window, where the weight is maximal.
    if (rate > 1.0) {
      long attack = -1;
      const long scan_to = std::min<long>(std::lround(target) + tolerance + frame, n);
      for (long s = std::max(p + 1, best - hop + 1); s < scan_to && attack < 0; ++s) {
        if (has_transient(input, s, hop)) {
          // A short attack makes the detector fire as the window first
          // catches it, so the attack itself sits near the end of
          // [s, s + hop).
          const long est = s + hop;
          if (est >= best && est < best + frame) {
            attack = est;
          }
        }
      }
      if (attack >= 0) {
        long off = attack - best;  // attack offset inside the window
        while (off < frame / 3 && best - hop >= p + 1) {
          best -= hop;
          off += hop;
        }
        while (off > 2 * frame / 3 && best + hop <= hi) {
          best += hop;
          off -= hop;
        }
      }
    }
    // Monotonicity: the analysis position never retreats. Re-covering an
    // already-played region is what duplicates attacks at slow rates
    // (SPRINT-01): the transient lock may run `p` a full hop ahead of the
    // slow-moving target; the search then stalls (advances by one sample)
    // until it catches back up instead of rewinding into the transient.
    p = std::max(best, p + 1);
  }

  for (std::size_t i = 0; i < static_cast<std::size_t>(n_out); ++i) {
    const float g = grid[i] > 1e-8f ? grid[i] : 1.f;
    for (int c = 0; c < ch; ++c) {
      out.data()[i * ch + c] = y[i * ch + c] / g;
    }
  }
  return out;
}

StatusOr<AudioBuffer> pitch_shift(const AudioBuffer& input, double semitones,
                                  const TimeStretchOptions& opt) {
  if (input.empty()) {
    return Status::error(StatusCode::InvalidArg, "pitch_shift: empty input");
  }
  if (!std::isfinite(semitones) || std::fabs(semitones) > 36.0) {
    return Status::error(StatusCode::InvalidArg, "pitch_shift: semitones out of [-36, 36]");
  }
  if (semitones == 0.0) {
    AudioBuffer out(input.num_frames(), input.format());
    std::copy(input.data(), input.data() + input.num_samples(), out.data());
    return out;
  }
  const double ratio = std::pow(2.0, semitones / 12.0);
  // Lengthen or shorten by the pitch ratio, then relabel the sample rate so
  // the audio plays `ratio` times higher: the resample brings the frame
  // count back to the original duration.
  auto stretched = time_stretch(input, 1.0 / ratio, opt);
  if (!stretched.ok()) {
    return stretched.status();
  }
  const int shifted_rate =
      std::max(1, static_cast<int>(std::lround(input.sample_rate() / ratio)));
  auto shifted = resample(*stretched, shifted_rate);
  if (!shifted.ok()) {
    return shifted.status();
  }
  shifted->set_format(input.format());
  return shifted;
}

}  // namespace dsp
}  // namespace oa
