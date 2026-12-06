#pragma once

#include <oa/core/core.hpp>

#include <string>
#include <string_view>

namespace oa {
namespace tts {

struct Options {
  std::string model_path;
  int sample_rate = 22050;
};

StatusOr<AudioBuffer> synthesize(std::string_view text, const Options& options = {});

}  // namespace tts
}  // namespace oa
