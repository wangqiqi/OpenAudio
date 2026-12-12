#include "ort_backend.hpp"

#include <onnxruntime_cxx_api.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace oa {
namespace dnn {
namespace internal {
namespace {

std::vector<const char*> to_cstr(const std::vector<std::string>& names) {
  std::vector<const char*> out;
  out.reserve(names.size());
  for (const std::string& name : names) {
    out.push_back(name.c_str());
  }
  return out;
}

class OrtBackend : public InferenceBackend {
 public:
  std::string name() const override { return "onnxruntime"; }

  Status load(const std::string& model_path, const SessionOptions& opt) override {
    try {
      Ort::SessionOptions options;
      if (opt.intra_op_threads > 0) {
        options.SetIntraOpNumThreads(opt.intra_op_threads);
      }
      options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
      if (!env_) {
        env_ = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "openaudio");
      }
      session_ = std::make_unique<Ort::Session>(*env_, model_path.c_str(), options);
      input_names_.clear();
      output_names_.clear();
      Ort::AllocatorWithDefaultOptions allocator;
      for (std::size_t i = 0; i < session_->GetInputCount(); ++i) {
        auto name = session_->GetInputNameAllocated(i, allocator);
        input_names_.emplace_back(name.get());
      }
      for (std::size_t i = 0; i < session_->GetOutputCount(); ++i) {
        auto name = session_->GetOutputNameAllocated(i, allocator);
        output_names_.emplace_back(name.get());
      }
    } catch (const std::exception& e) {
      session_.reset();
      return Status::error(StatusCode::BackendError,
                           std::string("dnn::onnxruntime: ") + e.what());
    }
    return Status::OK();
  }

  StatusOr<std::vector<Tensor>> run(const std::vector<Tensor>& inputs,
                                    const std::vector<std::string>& input_names,
                                    const std::vector<std::string>& output_names) override {
    if (!session_) {
      return Status::error(StatusCode::InvalidArg, "dnn::onnxruntime: load() a model first");
    }
    const std::vector<std::string>& in_names =
        input_names.empty() ? input_names_ : input_names;
    const std::vector<std::string>& out_names =
        output_names.empty() ? output_names_ : output_names;
    if (inputs.size() != in_names.size()) {
      return Status::error(StatusCode::InvalidArg,
                           "dnn::onnxruntime: input count mismatch");
    }
    try {
      // ORT keeps pointers, not copies: the buffers and shapes must outlive Run.
      std::vector<std::vector<float>> buffers;
      std::vector<std::vector<std::int64_t>> shapes;
      std::vector<Ort::Value> values;
      buffers.reserve(inputs.size());
      shapes.reserve(inputs.size());
      values.reserve(inputs.size());
      for (const Tensor& input : inputs) {
        if (input.shape.empty() || input.data.empty()) {
          return Status::error(StatusCode::InvalidArg,
                               "dnn::onnxruntime: empty input tensor");
        }
        buffers.push_back(input.data);
        shapes.emplace_back(input.shape.begin(), input.shape.end());
      }
      Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
      for (std::size_t i = 0; i < buffers.size(); ++i) {
        values.push_back(Ort::Value::CreateTensor<float>(
            memory, buffers[i].data(), buffers[i].size(), shapes[i].data(), shapes[i].size()));
      }
      std::vector<const char*> in_cstr = to_cstr(in_names);
      std::vector<const char*> out_cstr = to_cstr(out_names);
      std::vector<Ort::Value> outputs =
          session_->Run(Ort::RunOptions{nullptr}, in_cstr.data(), values.data(), values.size(),
                        out_cstr.data(), out_cstr.size());
      std::vector<Tensor> result;
      result.reserve(outputs.size());
      for (Ort::Value& value : outputs) {
        if (!value.IsTensor()) {
          return Status::error(StatusCode::BackendError,
                               "dnn::onnxruntime: non-tensor output");
        }
        const auto info = value.GetTensorTypeAndShapeInfo();
        const std::vector<std::int64_t> shape = info.GetShape();
        const std::size_t count = info.GetElementCount();
        const float* data = value.GetTensorData<float>();
        Tensor tensor;
        tensor.shape = shape;
        tensor.data.assign(data, data + count);
        result.push_back(std::move(tensor));
      }
      return result;
    } catch (const std::exception& e) {
      return Status::error(StatusCode::BackendError,
                           std::string("dnn::onnxruntime: ") + e.what());
    }
  }

  void unload() override { session_.reset(); }

 private:
  std::unique_ptr<Ort::Env> env_;
  std::unique_ptr<Ort::Session> session_;
  std::vector<std::string> input_names_;
  std::vector<std::string> output_names_;
};

}  // namespace

std::unique_ptr<InferenceBackend> createOrtBackend() {
  return std::unique_ptr<InferenceBackend>(new OrtBackend());
}

}  // namespace internal
}  // namespace dnn
}  // namespace oa
