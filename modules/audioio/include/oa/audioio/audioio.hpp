#pragma once

#include <oa/core/core.hpp>

#include <string>

namespace oa {
namespace audioio {

/// Device capture — OpenCV VideoCapture analogue. Stub in v0.1.
class AudioCapture {
 public:
  AudioCapture() = default;
  explicit AudioCapture(int device_index) { open(device_index); }

  Status open(int /*device_index*/ = 0) {
    return Status::error(StatusCode::NotImplemented, "AudioCapture::open not implemented");
  }
  void release() {}
  bool isOpened() const { return false; }

  Status read(AudioBuffer& /*out*/) {
    return Status::error(StatusCode::NotImplemented, "AudioCapture::read not implemented");
  }
};

/// Device playback stub.
class AudioPlayer {
 public:
  Status open(const AudioFormat& /*format*/, int /*device_index*/ = 0) {
    return Status::error(StatusCode::NotImplemented, "AudioPlayer::open not implemented");
  }
  void release() {}
  bool isOpened() const { return false; }

  Status write(const AudioBuffer& /*buffer*/) {
    return Status::error(StatusCode::NotImplemented, "AudioPlayer::write not implemented");
  }
};

}  // namespace audioio
}  // namespace oa
