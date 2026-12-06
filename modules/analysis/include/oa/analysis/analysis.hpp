#pragma once

#include <oa/core/core.hpp>

#include <utility>
#include <vector>

namespace oa {
namespace analysis {

struct VadOptions {
  int frame_length = 400;   // @16kHz ≈ 25ms
  int hop_length = 160;     // @16kHz ≈ 10ms
  float energy_threshold = 0.01f;
  /// If true, threshold = max(energy_threshold, percentile of frame energies).
  bool adaptive = true;
  float adaptive_percentile = 0.2f;  // relative to max energy
  float zcr_max = 0.35f;             // reject very noisy/fricative-only frames if energy mid
  bool use_zcr = false;
};

struct TimeSegment {
  double start_sec = 0.0;
  double end_sec = 0.0;
};

struct VadResult {
  std::vector<bool> speech;     // per frame
  std::vector<float> energy;    // RMS per frame
  std::vector<float> zcr;       // zero-crossing rate per frame
  int hop_length = 0;
  int frame_length = 0;
  int sample_rate = 0;
};

/// Energy (+ optional ZCR) voice activity detection.
StatusOr<VadResult> vadEnergy(const AudioBuffer& input, const VadOptions& opt = {});

/// Merge contiguous speech frames into time segments (seconds).
std::vector<TimeSegment> speechSegments(const VadResult& vad, int min_speech_frames = 3,
                                        int pad_frames = 1);

struct PitchOptions {
  int frame_length = 640;  // longer window helps low F0
  int hop_length = 160;
  float fmin = 80.f;
  float fmax = 400.f;
  float clarity_threshold = 0.35f;  // ACF peak / energy gate
};

struct PitchResult {
  std::vector<float> f0_hz;    // 0 => unvoiced
  std::vector<float> clarity;  // [0,1]-ish peak strength
  int hop_length = 0;
  int frame_length = 0;
  int sample_rate = 0;
};

/// Frame-wise F0 via normalized autocorrelation (in-tree, no third-party).
StatusOr<PitchResult> pitchF0(const AudioBuffer& input, const PitchOptions& opt = {});

}  // namespace analysis
}  // namespace oa
