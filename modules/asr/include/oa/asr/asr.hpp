#pragma once

#include <oa/core/core.hpp>

#include <string>

namespace oa {
namespace asr {

struct Options {
  std::string model_path;
  std::string language;
};

struct Transcript {
  std::string text;
};

StatusOr<Transcript> transcribe(const AudioBuffer& audio, const Options& options = {});

}  // namespace asr
}  // namespace oa
