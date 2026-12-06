#include <oa/audioio/audioio.hpp>

#include "backend.hpp"

#include <thread>
#include <utility>

namespace oa {
namespace audioio {

struct AudioPlayer::Impl {
  std::unique_ptr<DeviceBackend> backend;
  AudioFormat format{};
};

struct AudioCapture::Impl {
  std::unique_ptr<DeviceBackend> backend;
  AudioFormat format{};
};

AudioPlayer::AudioPlayer() : impl_(new Impl) { impl_->backend = create_native_backend(); }
AudioPlayer::~AudioPlayer() { release(); }

AudioPlayer::AudioPlayer(AudioPlayer&& other) noexcept : impl_(std::move(other.impl_)) {}

AudioPlayer& AudioPlayer::operator=(AudioPlayer&& other) noexcept {
  if (this != &other) {
    release();
    impl_ = std::move(other.impl_);
  }
  return *this;
}

Status AudioPlayer::open(const AudioFormat& format, int device_index) {
  if (!format.valid()) {
    return Status::error(StatusCode::InvalidArg, "AudioPlayer::open bad format");
  }
  if (!impl_ || !impl_->backend) {
    return Status::error(StatusCode::NotImplemented, "AudioPlayer: no backend");
  }
  release();
  impl_->format = format;
  return impl_->backend->open(BackendKind::Playback, format, device_index);
}

void AudioPlayer::release() {
  if (impl_ && impl_->backend) {
    impl_->backend->close();
  }
}

bool AudioPlayer::isOpened() const { return impl_ && impl_->backend && impl_->backend->is_open(); }

Status AudioPlayer::write(const AudioBuffer& buffer) {
  if (!isOpened()) {
    return Status::error(StatusCode::IoError, "AudioPlayer not open");
  }
  if (buffer.empty()) {
    return Status::OK();
  }
  if (buffer.num_channels() != impl_->format.num_channels) {
    return Status::error(StatusCode::InvalidArg, "AudioPlayer::write channel mismatch");
  }
  return impl_->backend->write(buffer.data(), buffer.num_frames(), buffer.num_channels());
}

Status AudioPlayer::drain() {
  if (!isOpened()) {
    return Status::error(StatusCode::IoError, "AudioPlayer not open");
  }
  return impl_->backend->drain();
}

Status play(const AudioBuffer& buffer, bool block) {
  if (buffer.empty()) {
    return Status::error(StatusCode::InvalidArg, "audioio::play empty buffer");
  }

  if (block) {
    AudioPlayer player;
    auto st = player.open(buffer.format());
    if (!st) {
      return st;
    }
    st = player.write(buffer);
    if (!st) {
      return st;
    }
    return player.drain();
  }

  // Non-blocking: own the player on a detached thread so the device stays open until drain.
  AudioBuffer copy = buffer.clone();
  std::thread([buf = std::move(copy)]() mutable {
    AudioPlayer player;
    if (!player.open(buf.format())) {
      return;
    }
    if (!player.write(buf)) {
      return;
    }
    (void)player.drain();
  }).detach();
  return Status::OK();
}

AudioCapture::AudioCapture() : impl_(new Impl) { impl_->backend = create_native_backend(); }
AudioCapture::AudioCapture(int device_index) : impl_(new Impl) {
  impl_->backend = create_native_backend();
  open(device_index);
}
AudioCapture::~AudioCapture() { release(); }

AudioCapture::AudioCapture(AudioCapture&& other) noexcept : impl_(std::move(other.impl_)) {}

AudioCapture& AudioCapture::operator=(AudioCapture&& other) noexcept {
  if (this != &other) {
    release();
    impl_ = std::move(other.impl_);
  }
  return *this;
}

Status AudioCapture::open(int device_index, const AudioFormat& format) {
  if (!format.valid()) {
    return Status::error(StatusCode::InvalidArg, "AudioCapture::open bad format");
  }
  if (!impl_ || !impl_->backend) {
    return Status::error(StatusCode::NotImplemented, "AudioCapture: no backend");
  }
  release();
  impl_->format = format;
  return impl_->backend->open(BackendKind::Capture, format, device_index);
}

void AudioCapture::release() {
  if (impl_ && impl_->backend) {
    impl_->backend->close();
  }
}

bool AudioCapture::isOpened() const { return impl_ && impl_->backend && impl_->backend->is_open(); }

Status AudioCapture::read(AudioBuffer& out, int max_frames) {
  if (!isOpened()) {
    return Status::error(StatusCode::IoError, "AudioCapture not open");
  }
  const int frames = max_frames > 0 ? max_frames : impl_->format.sample_rate / 10;
  out.resize(frames, impl_->format);
  int got = 0;
  auto st = impl_->backend->read(out.data(), frames, impl_->format.num_channels, &got);
  if (!st) {
    return st;
  }
  if (got <= 0) {
    return Status::error(StatusCode::IoError, "AudioCapture::read got 0 frames");
  }
  if (got != frames) {
    out = out.view(0, got);
  }
  return Status::OK();
}

}  // namespace audioio
}  // namespace oa
