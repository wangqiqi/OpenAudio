#include <oa/dnn/dnn.hpp>

#if defined(OA_WITH_ONNXRUNTIME)
#include "ort_backend.hpp"
#endif

#include <oa/core/log.hpp>

#include <cstdint>
#include <map>
#include <mutex>
#include <utility>

namespace oa {
namespace dnn {
namespace {

class NullBackend : public InferenceBackend {
 public:
  std::string name() const override { return "null"; }

  Status load(const std::string& /*model_path*/, const SessionOptions& /*opt*/) override {
    return Status::error(StatusCode::NotImplemented,
                         "dnn: no inference backend linked (enable WITH_ONNXRUNTIME)");
  }

  StatusOr<std::vector<Tensor>> run(const std::vector<Tensor>& /*inputs*/,
                                    const std::vector<std::string>& /*input_names*/,
                                    const std::vector<std::string>& /*output_names*/) override {
    return Status::error(StatusCode::NotImplemented, "dnn::NullBackend::run");
  }

  void unload() override {}
};

// Runtime backend registry shared by registerBackend / createBackend.
std::map<std::string, BackendFactory>& backend_registry() {
  static std::map<std::string, BackendFactory> map;
  return map;
}

std::mutex registry_mutex;

}  // namespace

Session::Session(std::unique_ptr<InferenceBackend> backend) : backend_(std::move(backend)) {}

Status Session::load(const std::string& model_path, const SessionOptions& opt) {
  if (!backend_) {
    return Status::error(StatusCode::InvalidArg, "Session: null backend");
  }
  return backend_->load(model_path, opt);
}

StatusOr<std::vector<Tensor>> Session::run(const std::vector<Tensor>& inputs,
                                           const std::vector<std::string>& input_names,
                                           const std::vector<std::string>& output_names) {
  if (!backend_) {
    return Status::error(StatusCode::InvalidArg, "Session: null backend");
  }
  return backend_->run(inputs, input_names, output_names);
}

StatusOr<std::vector<TensorMeta>> Session::inputInfo() {
  if (!backend_) {
    return Status::error(StatusCode::InvalidArg, "Session: null backend");
  }
  return backend_->inputInfo();
}

StatusOr<std::vector<TensorMeta>> Session::outputInfo() {
  if (!backend_) {
    return Status::error(StatusCode::InvalidArg, "Session: null backend");
  }
  return backend_->outputInfo();
}

StatusOr<std::vector<std::pair<std::string, std::string>>> Session::metadata() {
  if (!backend_) {
    return Status::error(StatusCode::InvalidArg, "Session: null backend");
  }
  return backend_->metadata();
}

void Session::unload() {
  if (backend_) {
    backend_->unload();
  }
}

std::string Session::backend_name() const {
  return backend_ ? backend_->name() : std::string("none");
}

std::unique_ptr<InferenceBackend> createBackend(const std::string& name) {
  if (name == "null" || name.empty()) {
    return std::unique_ptr<InferenceBackend>(new NullBackend());
  }
#if defined(OA_WITH_ONNXRUNTIME)
  if (name == "onnxruntime") {
    return internal::createOrtBackend();
  }
#endif
  // Registered factories come after the built-ins so "null"/"onnxruntime"
  // cannot be shadowed by a runtime registration.
  {
    auto& registry = backend_registry();
    std::lock_guard<std::mutex> lock(registry_mutex);
    auto it = registry.find(name);
    if (it != registry.end()) {
      return it->second();
    }
  }
  // Silent fallback made misconfiguration unobservable (S-3): without ORT
  // compiled in every named backend lands here, and the failure only
  // surfaces as a BackendError at load() — emit why.
  log_line(LogLevel::Warning,
           "dnn: backend '" + name + "' not available in this build — NullBackend active");
  return std::unique_ptr<InferenceBackend>(new NullBackend());
}

Status registerBackend(const std::string& name, BackendFactory factory) {
  if (name.empty() || name == "null" || name == "onnxruntime") {
    return Status::error(StatusCode::InvalidArg,
                         "dnn: backend name '" + name + "' cannot be registered");
  }
  if (factory == nullptr) {
    return Status::error(StatusCode::InvalidArg, "dnn: backend factory is null");
  }
  auto& registry = backend_registry();
  std::lock_guard<std::mutex> lock(registry_mutex);
  registry[name] = factory;
  return Status::OK();
}

StatusOr<Session> createSession(const std::string& backend) {
  auto b = createBackend(backend);
  if (!b) {
    return Status::error(StatusCode::BackendError, "createBackend failed");
  }
  return Session(std::move(b));
}

}  // namespace dnn
}  // namespace oa
