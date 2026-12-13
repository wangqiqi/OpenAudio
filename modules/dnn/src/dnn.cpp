#include <oa/dnn/dnn.hpp>

#if defined(OA_WITH_ONNXRUNTIME)
#include "ort_backend.hpp"
#endif

#include <oa/core/log.hpp>

#include <cstdint>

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
  // Silent fallback made misconfiguration unobservable (S-3): without ORT
  // compiled in every named backend lands here, and the failure only
  // surfaces as a BackendError at load() — emit why.
  log_line(LogLevel::Warning,
           "dnn: backend '" + name + "' not available in this build — NullBackend active");
  return std::unique_ptr<InferenceBackend>(new NullBackend());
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
