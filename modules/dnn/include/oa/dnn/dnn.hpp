#pragma once

#include <oa/core/core.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace oa {
namespace dnn {

/// Tensor data type (compat layer; maps to ORT/TF types internally).
enum class DataType { Float32, Int64, Bool };

/// Framework-agnostic tensor (compat layer; not ORT/TF types).
struct Tensor {
  DataType type = DataType::Float32;
  std::vector<float> data;                /// Used when type == Float32
  std::vector<std::int64_t> i64_data;     /// Used when type == Int64
  std::vector<std::uint8_t> b_data;       /// Used when type == Bool (0/1 per element)
  std::vector<std::int64_t> shape;

  std::size_t numel() const {
    // Rank-0 (scalar) tensors hold one element — numpy semantics. scalars are
    // real ONNX inputs (silero-vad's sr flag), not degenerate shapes.
    if (shape.empty()) {
      return 1;
    }
    std::size_t n = 1;
    for (auto d : shape) {
      n *= static_cast<std::size_t>(d);
    }
    return n;
  }
};

struct SessionOptions {
  int intra_op_threads = 0;  // 0 => backend default
  bool use_gpu = false;
};

/// Backend plugin interface. Implementations live in src/ and may link ORT privately.
class InferenceBackend {
 public:
  virtual ~InferenceBackend() = default;

  virtual std::string name() const = 0;
  virtual Status load(const std::string& model_path, const SessionOptions& opt = {}) = 0;
  virtual StatusOr<std::vector<Tensor>> run(
      const std::vector<Tensor>& inputs,
      const std::vector<std::string>& input_names = {},
      const std::vector<std::string>& output_names = {}) = 0;
  virtual void unload() = 0;
};

/// Public session facade — task modules (asr/tts/…) depend only on this.
class Session {
 public:
  Session() = default;
  explicit Session(std::unique_ptr<InferenceBackend> backend);

  Status load(const std::string& model_path, const SessionOptions& opt = {});
  StatusOr<std::vector<Tensor>> run(const std::vector<Tensor>& inputs,
                                    const std::vector<std::string>& input_names = {},
                                    const std::vector<std::string>& output_names = {});
  void unload();

  bool valid() const { return static_cast<bool>(backend_); }
  std::string backend_name() const;

 private:
  std::unique_ptr<InferenceBackend> backend_;
};

/// Factory: "null" always available; "onnxruntime" when built with WITH_ONNXRUNTIME.
std::unique_ptr<InferenceBackend> createBackend(const std::string& name = "null");

/// Convenience: Session with named backend.
StatusOr<Session> createSession(const std::string& backend = "null");

}  // namespace dnn
}  // namespace oa
