#include "ort_backend.hpp"

#include <oa/core/log.hpp>
#include <onnxruntime_cxx_api.h>

#include <cstdint>
#include <memory>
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
        // ONNXRUNTIME_ROOT is a free path: a header/lib version mismatch is
        // silent UB (the ORT C++ API has broken ABI across releases), so the
        // first successful load announces the runtime actually linked
        // (review-2026-12 FB-9). One line, optional builds only — routed
        // through the library log policy (silent by default; hosts with a
        // sink see it) rather than a bare fprintf(stderr).
        log_line(LogLevel::Info,
                 std::string("dnn::onnxruntime: runtime version ") +
                     Ort::GetVersionString());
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
      std::vector<std::vector<float>> float_buffers;
      std::vector<std::vector<std::int64_t>> int64_buffers;
      // bool buffers: ORT wants bool*, our storage is uint8_t (0/1) — staged.
      std::vector<std::unique_ptr<bool[]>> bool_buffers;
      std::vector<std::vector<std::int64_t>> shapes;
      std::vector<Ort::Value> values;
      float_buffers.reserve(inputs.size());
      int64_buffers.reserve(inputs.size());
      shapes.reserve(inputs.size());
      values.reserve(inputs.size());
      for (std::size_t in_idx = 0; in_idx < inputs.size(); ++in_idx) {
        const Tensor& input = inputs[in_idx];
        const std::string at = " (input " + std::to_string(in_idx) +
                               (in_idx < in_names.size() ? ": " + in_names[in_idx] : "") + ")";
        // Rank-0 scalar tensors (silero-vad's sr flag) are valid ONNX inputs:
        // empty shape, exactly one element. Anything else must declare shape.
        if (input.shape.empty() && input.numel() != 1) {
          return Status::error(StatusCode::InvalidArg,
                               "dnn::onnxruntime: empty input tensor shape" + at +
                                   " (only single-element scalars may omit the shape)");
        }
        shapes.emplace_back(input.shape.begin(), input.shape.end());
        if (input.type == DataType::Int64) {
          if (input.i64_data.empty()) {
            return Status::error(StatusCode::InvalidArg,
                                 "dnn::onnxruntime: empty int64 input tensor" + at);
          }
          float_buffers.emplace_back();  // unused placeholder
          int64_buffers.push_back(input.i64_data);
          bool_buffers.emplace_back();
        } else if (input.type == DataType::Bool) {
          if (input.b_data.empty()) {
            return Status::error(StatusCode::InvalidArg,
                                 "dnn::onnxruntime: empty bool input tensor" + at);
          }
          float_buffers.emplace_back();  // unused placeholder
          int64_buffers.emplace_back();  // unused placeholder
          auto buf = std::make_unique<bool[]>(input.b_data.size());
          for (std::size_t i = 0; i < input.b_data.size(); ++i) {
            buf[i] = input.b_data[i] != 0;
          }
          bool_buffers.push_back(std::move(buf));
        } else {
          if (input.data.empty()) {
            return Status::error(StatusCode::InvalidArg,
                                 "dnn::onnxruntime: empty float input tensor" + at);
          }
          float_buffers.push_back(input.data);
          int64_buffers.emplace_back();  // unused placeholder
          bool_buffers.emplace_back();
        }
      }
      Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
      for (std::size_t i = 0; i < inputs.size(); ++i) {
        if (inputs[i].type == DataType::Int64) {
          values.push_back(Ort::Value::CreateTensor<std::int64_t>(
              memory, int64_buffers[i].data(), int64_buffers[i].size(), shapes[i].data(),
              shapes[i].size()));
        } else if (inputs[i].type == DataType::Bool) {
          values.push_back(Ort::Value::CreateTensor<bool>(
              memory, bool_buffers[i].get(), inputs[i].b_data.size(), shapes[i].data(),
              shapes[i].size()));
        } else {
          values.push_back(Ort::Value::CreateTensor<float>(
              memory, float_buffers[i].data(), float_buffers[i].size(), shapes[i].data(),
              shapes[i].size()));
        }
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
        Tensor tensor;
        tensor.shape = shape;
        auto elem_type = info.GetElementType();
        if (elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64) {
          tensor.type = DataType::Int64;
          const std::int64_t* data = value.GetTensorData<std::int64_t>();
          tensor.i64_data.assign(data, data + count);
        } else if (elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL) {
          tensor.type = DataType::Bool;
          const bool* data = value.GetTensorData<bool>();
          tensor.b_data.assign(data, data + count);
        } else {
          tensor.type = DataType::Float32;
          const float* data = value.GetTensorData<float>();
          tensor.data.assign(data, data + count);
        }
        result.push_back(std::move(tensor));
      }
      return result;
    } catch (const std::exception& e) {
      return Status::error(StatusCode::BackendError,
                           std::string("dnn::onnxruntime: ") + e.what());
    }
  }

  void unload() override { session_.reset(); }

  // ── Graph introspection (dnn::TensorMeta) ─────────────────────────────────
  // Element types outside the compat layer's DataType set (int8/float16
  // weights stay inside ORT; only graph I/O is surfaced) report an error
  // rather than guessing.

  StatusOr<std::vector<TensorMeta>> inputInfo() override {
    return tensorInfos(/*inputs=*/true);
  }

  StatusOr<std::vector<TensorMeta>> outputInfo() override {
    return tensorInfos(/*inputs=*/false);
  }

  StatusOr<std::vector<std::pair<std::string, std::string>>> metadata() override {
    if (!session_) {
      return Status::error(StatusCode::InvalidArg, "dnn::onnxruntime: load() a model first");
    }
    try {
      Ort::AllocatorWithDefaultOptions allocator;
      auto model_meta = session_->GetModelMetadata();
      auto keys = model_meta.GetCustomMetadataMapKeysAllocated(allocator);
      std::vector<std::pair<std::string, std::string>> out;
      out.reserve(keys.size());
      for (std::size_t i = 0; i < keys.size(); ++i) {
        auto key = std::string(keys[i].get());
        auto value = model_meta.LookupCustomMetadataMapAllocated(key.c_str(), allocator);
        out.emplace_back(std::move(key), value ? std::string(value.get()) : std::string());
      }
      return out;
    } catch (const std::exception& e) {
      return Status::error(StatusCode::BackendError,
                           std::string("dnn::onnxruntime: metadata: ") + e.what());
    }
  }

 private:
  StatusOr<std::vector<TensorMeta>> tensorInfos(bool inputs) {
    if (!session_) {
      return Status::error(StatusCode::InvalidArg, "dnn::onnxruntime: load() a model first");
    }
    try {
      Ort::AllocatorWithDefaultOptions allocator;
      const std::size_t count =
          inputs ? session_->GetInputCount() : session_->GetOutputCount();
      std::vector<TensorMeta> out;
      out.reserve(count);
      for (std::size_t i = 0; i < count; ++i) {
        auto type_info = inputs ? session_->GetInputTypeInfo(i) : session_->GetOutputTypeInfo(i);
        auto tensor_info = type_info.GetTensorTypeAndShapeInfo();
        TensorMeta meta;
        auto name = inputs ? session_->GetInputNameAllocated(i, allocator)
                           : session_->GetOutputNameAllocated(i, allocator);
        meta.name = name.get();
        meta.shape = tensor_info.GetShape();
        const auto elem = tensor_info.GetElementType();
        if (elem == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
          meta.type = DataType::Float32;
        } else if (elem == ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64) {
          meta.type = DataType::Int64;
        } else if (elem == ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL) {
          meta.type = DataType::Bool;
        } else {
          return Status::error(
              StatusCode::BackendError,
              "dnn::onnxruntime: unsupported graph element type on " + meta.name);
        }
        out.push_back(std::move(meta));
      }
      return out;
    } catch (const std::exception& e) {
      return Status::error(StatusCode::BackendError,
                           std::string("dnn::onnxruntime: tensor info: ") + e.what());
    }
  }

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
