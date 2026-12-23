#pragma once

#include <oa/core/core.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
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

/// Static description of one graph input/output (from the loaded model).
/// Dynamic axes report -1; a rank-0 scalar has an empty shape. Order matches
/// the graph declaration, i.e. the positional order run() maps to.
struct TensorMeta {
  std::string name;
  DataType type = DataType::Float32;
  std::vector<std::int64_t> shape;
};

struct SessionOptions {
  int intra_op_threads = 0;  // 0 => backend default
  bool use_gpu = false;
};

/// Backend plugin interface. Implementations live in src/ and may link ORT
/// privately; extra backends can also be registered at runtime via
/// registerBackend(). The info/metadata queries carry default
/// "not implemented" answers so a minimal backend only needs load/run.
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

  /// Graph-declared input descriptions; meaningful after a successful load().
  virtual StatusOr<std::vector<TensorMeta>> inputInfo() {
    return Status::error(StatusCode::NotImplemented, "dnn: inputInfo not implemented");
  }

  /// Graph-declared output descriptions; meaningful after a successful load().
  virtual StatusOr<std::vector<TensorMeta>> outputInfo() {
    return Status::error(StatusCode::NotImplemented, "dnn: outputInfo not implemented");
  }

  /// Model-custom key/value metadata (ONNX custom_metadata_map); empty when
  /// the format carries none.
  virtual StatusOr<std::vector<std::pair<std::string, std::string>>> metadata() {
    return Status::error(StatusCode::NotImplemented, "dnn: metadata not implemented");
  }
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

  /// Graph-declared input/output descriptions (order = positional run() order).
  StatusOr<std::vector<TensorMeta>> inputInfo();
  /// Graph-declared output descriptions. No in-tree consumer today (moonshine
  /// probes input count via inputInfo()); kept because backends can supply it
  /// and downstream users may need output shapes without a trial run.
  StatusOr<std::vector<TensorMeta>> outputInfo();
  /// Model-custom key/value metadata.
  StatusOr<std::vector<std::pair<std::string, std::string>>> metadata();

  bool valid() const { return static_cast<bool>(backend_); }
  std::string backend_name() const;

 private:
  std::unique_ptr<InferenceBackend> backend_;
};

/// Factory: "null" always available; "onnxruntime" when built with WITH_ONNXRUNTIME.
std::unique_ptr<InferenceBackend> createBackend(const std::string& name = "null");

/// Backend factory function (see registerBackend).
using BackendFactory = std::unique_ptr<InferenceBackend> (*)();

/// Runtime registration for extra backends (tests, plugin hosts): after
/// `registerBackend("fake", factory)`, createBackend("fake") calls `factory()`.
/// Re-registering a name replaces its factory; the built-in names ("null",
/// "onnxruntime") cannot be shadowed. Registration vs createBackend is not
/// synchronized — set up backends before spawning inference threads.
Status registerBackend(const std::string& name, BackendFactory factory);

/// Convenience: Session with named backend.
StatusOr<Session> createSession(const std::string& backend = "null");

}  // namespace dnn
}  // namespace oa
