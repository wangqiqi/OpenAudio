#include <oa/asr/asr.hpp>

namespace oa {
namespace asr {

StatusOr<Transcript> transcribe(const AudioBuffer& /*audio*/, const Options& /*options*/) {
  return Status::error(StatusCode::NotImplemented, "asr::transcribe not implemented");
}

}  // namespace asr
}  // namespace oa
