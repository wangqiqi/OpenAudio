#include <oa/analysis/analysis.hpp>

#include <oa/core/parallel.hpp>
#include <oa/dsp/mono.hpp>

#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace oa {
namespace analysis {
namespace {

// Frames quieter than this are reported at this level instead of -inf.
constexpr double kFloorDb = -200.0;

// RMS level of every frame in dBFS. Frames are independent, so they run in
// parallel and each writes only its own output slot.
std::vector<float> frame_levels_db(const std::vector<float>& mono, int frame_length,
                                   int hop_length) {
  const int n_frames = 1 + (static_cast<int>(mono.size()) - frame_length) / hop_length;
  std::vector<float> db(static_cast<std::size_t>(n_frames), 0.f);
  oa::parallel_for(0, n_frames, 64, [&](int fb, int fe) {
    for (int f = fb; f < fe; ++f) {
      const float* x = mono.data() + static_cast<std::size_t>(f * hop_length);
      double energy = 0.0;
      for (int i = 0; i < frame_length; ++i) {
        energy += static_cast<double>(x[i]) * x[i];
      }
      const double rms = std::sqrt(energy / frame_length);
      db[static_cast<std::size_t>(f)] =
          static_cast<float>(20.0 * std::log10(std::max(rms, 1e-10)));
    }
  });
  return db;
}

}  // namespace

StatusOr<SnrResult> estimateSnr(const AudioBuffer& input, const SnrOptions& opt) {
  if (input.empty() || opt.frame_length <= 0 || opt.hop_length <= 0) {
    return Status::error(StatusCode::InvalidArg, "estimateSnr: bad args");
  }
  if (input.num_frames() < opt.frame_length) {
    return Status::error(StatusCode::InvalidArg, "estimateSnr: too short");
  }
  if (!(opt.noise_percentile >= 0.f && opt.noise_percentile < opt.signal_percentile &&
        opt.signal_percentile <= 1.f)) {
    return Status::error(StatusCode::InvalidArg, "estimateSnr: bad percentiles");
  }

  SnrResult out;
  out.frame_db = frame_levels_db(dsp::mix_to_mono(input), opt.frame_length, opt.hop_length);
  out.noise_db = internal::quantile(out.frame_db, opt.noise_percentile);
  out.signal_db = internal::quantile(out.frame_db, opt.signal_percentile);
  out.snr_db = out.signal_db - out.noise_db;
  return out;
}

StatusOr<std::vector<TimeSegment>> nonsilentSegments(const AudioBuffer& input,
                                                     const SilenceOptions& opt) {
  if (input.empty() || opt.frame_length <= 0 || opt.hop_length <= 0) {
    return Status::error(StatusCode::InvalidArg, "nonsilentSegments: bad args");
  }
  if (input.num_frames() < opt.frame_length) {
    return Status::error(StatusCode::InvalidArg, "nonsilentSegments: too short");
  }
  if (!(opt.top_db >= 0.f)) {
    return Status::error(StatusCode::InvalidArg, "nonsilentSegments: top_db must be >= 0");
  }

  const std::vector<float> db =
      frame_levels_db(dsp::mix_to_mono(input), opt.frame_length, opt.hop_length);
  const float ref = *std::max_element(db.begin(), db.end());
  std::vector<TimeSegment> segs;
  if (ref <= kFloorDb) {
    return segs;  // digital silence: nothing stands out
  }
  std::vector<bool> active(db.size(), false);
  for (std::size_t f = 0; f < db.size(); ++f) {
    active[f] = db[f] >= ref - opt.top_db;
  }
  return internal::segments_from_mask(active, 1, 0, opt.hop_length, opt.frame_length,
                                      input.sample_rate());
}

}  // namespace analysis
}  // namespace oa
