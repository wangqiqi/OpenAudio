#pragma once

#include <oa/core/core.hpp>

#include <vector>

namespace oa {
namespace analysis {

struct VadOptions {
  float energy_threshold = 0.01f;
  int frame_length = 400;
  int hop_length = 160;
};

struct VadResult {
  std::vector<bool> speech;  // per frame
  int hop_length = 0;
};

/// Energy-based VAD stub surface; simple energy gate implemented for smoke use.
StatusOr<VadResult> vadEnergy(const AudioBuffer& input, const VadOptions& opt = {});

StatusOr<std::vector<float>> pitchF0(const AudioBuffer& input);

}  // namespace analysis
}  // namespace oa
