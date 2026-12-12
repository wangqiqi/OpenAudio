#pragma once

// Private: the onnxruntime backend. ORT headers/types stay inside the .cpp so
// the public oa/** surface never includes a third-party header.

#include <oa/dnn/dnn.hpp>

#include <memory>

namespace oa {
namespace dnn {
namespace internal {

std::unique_ptr<InferenceBackend> createOrtBackend();

}  // namespace internal
}  // namespace dnn
}  // namespace oa
