#pragma once

#include <oa/features/mel.hpp>

namespace oa {
namespace features {

struct MfccOptions {
  MelOptions mel;
  int n_mfcc = 13;
};

StatusOr<Spectrogram> mfcc(const AudioBuffer& input, const MfccOptions& opt = {});

}  // namespace features
}  // namespace oa
