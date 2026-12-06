#include "backend.hpp"

namespace oa {
namespace audioio {
namespace {

class NullBackend final : public DeviceBackend {
 public:
  const char* name() const override { return "null"; }

  Status open(BackendKind, const AudioFormat&, int) override {
    return Status::error(StatusCode::NotImplemented,
                         "audioio: no native backend for this platform");
  }
  void close() override {}
  bool is_open() const override { return false; }
  Status write(const float*, int, int) override {
    return Status::error(StatusCode::NotImplemented, "audioio: null backend");
  }
  Status read(float*, int, int, int*) override {
    return Status::error(StatusCode::NotImplemented, "audioio: null backend");
  }
  Status drain() override {
    return Status::error(StatusCode::NotImplemented, "audioio: null backend");
  }
};

}  // namespace

std::unique_ptr<DeviceBackend> create_native_backend() {
  return std::unique_ptr<DeviceBackend>(new NullBackend());
}

}  // namespace audioio
}  // namespace oa
