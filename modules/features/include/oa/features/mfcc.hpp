#pragma once

#include <oa/features/mel.hpp>

namespace oa {
namespace features {

// MFCC inherits the mel conventions documented in mel.hpp (HTK mel scale,
// no pre-emphasis, no band normalization); the DCT stage does not rescale.

struct MfccOptions {
  MelOptions mel;
  int n_mfcc = 13;
};

StatusOr<Spectrogram> mfcc(const AudioBuffer& input, const MfccOptions& opt = {});

}  // namespace features
}  // namespace oa
