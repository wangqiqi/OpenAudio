#include <oa/tts/tts.hpp>

namespace oa {
namespace tts {

StatusOr<AudioBuffer> synthesize(std::string_view /*text*/, const Options& /*options*/) {
  return Status::error(StatusCode::NotImplemented, "tts::synthesize not implemented");
}

}  // namespace tts
}  // namespace oa
