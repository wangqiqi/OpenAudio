#pragma once

#include <oa/core/core.hpp>

#include <string>
#include <string_view>

namespace oa {
namespace generation {

struct Options {
  std::string model_path;
  int sample_rate = 16000;
  float duration_sec = 1.f;
};

StatusOr<AudioBuffer> generate(std::string_view prompt, const Options& options = {});

}  // namespace generation
}  // namespace oa
