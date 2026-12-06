#pragma once

#include <oa/core/core.hpp>

#include <memory>
#include <string>
#include <vector>

namespace oa {
namespace dnn {

struct Tensor {
  std::vector<float> data;
  std::vector<int64_t> shape;
};

/// Inference backend abstraction (ONNX Runtime first target).
class InferenceBackend {
 public:
  virtual ~InferenceBackend() = default;
  virtual Status load(const std::string& model_path) = 0;
  virtual StatusOr<std::vector<Tensor>> run(const std::vector<Tensor>& inputs) = 0;
  virtual void unload() = 0;
};

/// Placeholder backend — always NotImplemented until ORT is wired.
class NullBackend : public InferenceBackend {
 public:
  Status load(const std::string& /*model_path*/) override {
    return Status::error(StatusCode::NotImplemented, "dnn::NullBackend::load");
  }
  StatusOr<std::vector<Tensor>> run(const std::vector<Tensor>& /*inputs*/) override {
    return Status::error(StatusCode::NotImplemented, "dnn::NullBackend::run");
  }
  void unload() override {}
};

std::unique_ptr<InferenceBackend> createBackend(const std::string& /*name*/ = "null");

}  // namespace dnn
}  // namespace oa
