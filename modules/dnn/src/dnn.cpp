#include <oa/dnn/dnn.hpp>

namespace oa {
namespace dnn {

std::unique_ptr<InferenceBackend> createBackend(const std::string& /*name*/) {
  return std::unique_ptr<InferenceBackend>(new NullBackend());
}

}  // namespace dnn
}  // namespace oa
