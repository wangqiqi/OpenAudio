#pragma once

#include <oa/core/core.hpp>

#include <memory>

namespace oa {
namespace audioio {

enum class BackendKind { Playback, Capture };

/// Platform device backend (ALSA / WASAPI / CoreAudio).
class DeviceBackend {
 public:
  virtual ~DeviceBackend() = default;

  virtual const char* name() const = 0;
  virtual Status open(BackendKind kind, const AudioFormat& format, int device_index) = 0;
  virtual void close() = 0;
  virtual bool is_open() const = 0;

  /// Interleaved float32 [-1, 1].
  virtual Status write(const float* interleaved, int frames, int channels) = 0;
  virtual Status read(float* interleaved, int frames, int channels, int* got_frames) = 0;
  virtual Status drain() = 0;
};

/// Factory: returns the native backend for this OS.
std::unique_ptr<DeviceBackend> create_native_backend();

}  // namespace audioio
}  // namespace oa
