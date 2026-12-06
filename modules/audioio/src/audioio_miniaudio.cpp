#include <oa/audioio/audioio.hpp>

#if defined(OA_WITH_MINIAUDIO)

#include "miniaudio/miniaudio.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace oa {
namespace audioio {
namespace {

struct RingBuffer {
  std::vector<float> data;
  std::size_t capacity_frames = 0;
  std::size_t channels = 1;
  std::size_t read_pos = 0;
  std::size_t write_pos = 0;
  std::size_t available = 0;
  std::mutex mu;
  std::condition_variable cv_space;
  std::condition_variable cv_data;
  bool closed = false;

  void init(std::size_t frames, std::size_t ch) {
    channels = ch;
    capacity_frames = frames;
    data.assign(frames * ch, 0.f);
    read_pos = write_pos = available = 0;
    closed = false;
  }

  std::size_t write(const float* src, std::size_t frames) {
    std::unique_lock<std::mutex> lock(mu);
    cv_space.wait(lock, [&] { return closed || available < capacity_frames; });
    if (closed) {
      return 0;
    }
    const std::size_t space = capacity_frames - available;
    const std::size_t n = std::min(frames, space);
    for (std::size_t i = 0; i < n; ++i) {
      const std::size_t base = write_pos * channels;
      for (std::size_t c = 0; c < channels; ++c) {
        data[base + c] = src[i * channels + c];
      }
      write_pos = (write_pos + 1) % capacity_frames;
    }
    available += n;
    cv_data.notify_all();
    return n;
  }

  std::size_t read(float* dst, std::size_t frames) {
    std::lock_guard<std::mutex> lock(mu);
    const std::size_t n = std::min(frames, available);
    for (std::size_t i = 0; i < n; ++i) {
      const std::size_t base = read_pos * channels;
      for (std::size_t c = 0; c < channels; ++c) {
        dst[i * channels + c] = data[base + c];
      }
      read_pos = (read_pos + 1) % capacity_frames;
    }
    available -= n;
    // zero remainder
    if (n < frames) {
      std::fill(dst + n * channels, dst + frames * channels, 0.f);
    }
    cv_space.notify_all();
    return n;
  }

  void close() {
    std::lock_guard<std::mutex> lock(mu);
    closed = true;
    cv_space.notify_all();
    cv_data.notify_all();
  }

  bool empty() {
    std::lock_guard<std::mutex> lock(mu);
    return available == 0;
  }
};

}  // namespace

struct AudioPlayer::Impl {
  ma_device device{};
  RingBuffer ring;
  AudioFormat format{};
  bool opened = false;
};

struct AudioCapture::Impl {
  ma_device device{};
  RingBuffer ring;
  AudioFormat format{};
  bool opened = false;
};

namespace {

void playback_callback(ma_device* pDevice, void* pOutput, const void* /*pInput*/,
                       ma_uint32 frameCount) {
  auto* ring = static_cast<RingBuffer*>(pDevice->pUserData);
  ring->read(static_cast<float*>(pOutput), frameCount);
}

void capture_callback(ma_device* pDevice, void* /*pOutput*/, const void* pInput,
                      ma_uint32 frameCount) {
  auto* ring = static_cast<RingBuffer*>(pDevice->pUserData);
  // Non-blocking write: drop if full
  std::unique_lock<std::mutex> lock(ring->mu, std::try_to_lock);
  if (!lock.owns_lock()) {
    return;
  }
  const float* src = static_cast<const float*>(pInput);
  const std::size_t space = ring->capacity_frames - ring->available;
  const std::size_t n = std::min<std::size_t>(frameCount, space);
  for (std::size_t i = 0; i < n; ++i) {
    const std::size_t base = ring->write_pos * ring->channels;
    for (std::size_t c = 0; c < ring->channels; ++c) {
      ring->data[base + c] = src[i * ring->channels + c];
    }
    ring->write_pos = (ring->write_pos + 1) % ring->capacity_frames;
  }
  ring->available += n;
  ring->cv_data.notify_all();
}

}  // namespace

AudioPlayer::AudioPlayer() : impl_(new Impl) {}
AudioPlayer::~AudioPlayer() { release(); }
AudioPlayer::AudioPlayer(AudioPlayer&&) noexcept = default;
AudioPlayer& AudioPlayer::operator=(AudioPlayer&&) noexcept = default;

Status AudioPlayer::open(const AudioFormat& format, int /*device_index*/) {
  if (!format.valid()) {
    return Status::error(StatusCode::InvalidArg, "AudioPlayer::open bad format");
  }
  release();
  impl_->format = format;
  impl_->ring.init(static_cast<std::size_t>(format.sample_rate) * 2,  // 2s ring
                   static_cast<std::size_t>(format.num_channels));

  ma_device_config config = ma_device_config_init(ma_device_type_playback);
  config.playback.format = ma_format_f32;
  config.playback.channels = static_cast<ma_uint32>(format.num_channels);
  config.sampleRate = static_cast<ma_uint32>(format.sample_rate);
  config.dataCallback = playback_callback;
  config.pUserData = &impl_->ring;

  if (ma_device_init(nullptr, &config, &impl_->device) != MA_SUCCESS) {
    return Status::error(StatusCode::IoError, "AudioPlayer: ma_device_init failed");
  }
  if (ma_device_start(&impl_->device) != MA_SUCCESS) {
    ma_device_uninit(&impl_->device);
    return Status::error(StatusCode::IoError, "AudioPlayer: ma_device_start failed");
  }
  impl_->opened = true;
  return Status::OK();
}

void AudioPlayer::release() {
  if (!impl_) {
    return;
  }
  if (impl_->opened) {
    impl_->ring.close();
    ma_device_uninit(&impl_->device);
    impl_->opened = false;
  }
}

bool AudioPlayer::isOpened() const { return impl_ && impl_->opened; }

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

  const float* src = buffer.data();
  std::size_t remaining = static_cast<std::size_t>(buffer.num_frames());
  while (remaining > 0) {
    const std::size_t n = impl_->ring.write(src, remaining);
    if (n == 0) {
      return Status::error(StatusCode::IoError, "AudioPlayer::write aborted");
    }
    src += n * static_cast<std::size_t>(impl_->format.num_channels);
    remaining -= n;
  }
  return Status::OK();
}

Status AudioPlayer::drain() {
  if (!isOpened()) {
    return Status::error(StatusCode::IoError, "AudioPlayer not open");
  }
  for (int i = 0; i < 5000; ++i) {
    if (impl_->ring.empty()) {
      // small settle for device buffer
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      return Status::OK();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return Status::OK();
}

Status play(const AudioBuffer& buffer, bool block) {
  if (buffer.empty()) {
    return Status::error(StatusCode::InvalidArg, "audioio::play empty buffer");
  }
  AudioPlayer player;
  auto st = player.open(buffer.format());
  if (!st) {
    return st;
  }
  st = player.write(buffer);
  if (!st) {
    return st;
  }
  if (block) {
    return player.drain();
  }
  // Non-blocking: keep playing until player destructor — not useful; require block for now.
  return player.drain();
}

AudioCapture::AudioCapture() : impl_(new Impl) {}
AudioCapture::AudioCapture(int device_index) : impl_(new Impl) { open(device_index); }
AudioCapture::~AudioCapture() { release(); }
AudioCapture::AudioCapture(AudioCapture&&) noexcept = default;
AudioCapture& AudioCapture::operator=(AudioCapture&&) noexcept = default;

Status AudioCapture::open(int /*device_index*/, const AudioFormat& format) {
  if (!format.valid()) {
    return Status::error(StatusCode::InvalidArg, "AudioCapture::open bad format");
  }
  release();
  impl_->format = format;
  impl_->ring.init(static_cast<std::size_t>(format.sample_rate) * 2,
                   static_cast<std::size_t>(format.num_channels));

  ma_device_config config = ma_device_config_init(ma_device_type_capture);
  config.capture.format = ma_format_f32;
  config.capture.channels = static_cast<ma_uint32>(format.num_channels);
  config.sampleRate = static_cast<ma_uint32>(format.sample_rate);
  config.dataCallback = capture_callback;
  config.pUserData = &impl_->ring;

  if (ma_device_init(nullptr, &config, &impl_->device) != MA_SUCCESS) {
    return Status::error(StatusCode::IoError, "AudioCapture: ma_device_init failed");
  }
  if (ma_device_start(&impl_->device) != MA_SUCCESS) {
    ma_device_uninit(&impl_->device);
    return Status::error(StatusCode::IoError, "AudioCapture: ma_device_start failed");
  }
  impl_->opened = true;
  return Status::OK();
}

void AudioCapture::release() {
  if (!impl_) {
    return;
  }
  if (impl_->opened) {
    impl_->ring.close();
    ma_device_uninit(&impl_->device);
    impl_->opened = false;
  }
}

bool AudioCapture::isOpened() const { return impl_ && impl_->opened; }

Status AudioCapture::read(AudioBuffer& out, int max_frames) {
  if (!isOpened()) {
    return Status::error(StatusCode::IoError, "AudioCapture not open");
  }
  const int frames = max_frames > 0 ? max_frames : impl_->format.sample_rate / 10;
  out.resize(frames, impl_->format);

  std::unique_lock<std::mutex> lock(impl_->ring.mu);
  impl_->ring.cv_data.wait_for(lock, std::chrono::milliseconds(500),
                               [&] { return impl_->ring.available > 0 || impl_->ring.closed; });
  const std::size_t n = std::min(static_cast<std::size_t>(frames), impl_->ring.available);
  for (std::size_t i = 0; i < n; ++i) {
    const std::size_t base = impl_->ring.read_pos * impl_->ring.channels;
    for (std::size_t c = 0; c < impl_->ring.channels; ++c) {
      out.data()[i * impl_->ring.channels + c] = impl_->ring.data[base + c];
    }
    impl_->ring.read_pos = (impl_->ring.read_pos + 1) % impl_->ring.capacity_frames;
  }
  impl_->ring.available -= n;
  impl_->ring.cv_space.notify_all();
  lock.unlock();

  if (n == 0) {
    return Status::error(StatusCode::IoError, "AudioCapture::read timeout");
  }
  if (static_cast<int>(n) != frames) {
    // shrink by creating a view-sized buffer
    AudioBuffer trimmed = out.view(0, static_cast<int>(n));
    out = std::move(trimmed);
  }
  return Status::OK();
}

}  // namespace audioio
}  // namespace oa

#else  // !OA_WITH_MINIAUDIO

namespace oa {
namespace audioio {

struct AudioPlayer::Impl {};
struct AudioCapture::Impl {};

AudioPlayer::AudioPlayer() : impl_(new Impl) {}
AudioPlayer::~AudioPlayer() = default;
AudioPlayer::AudioPlayer(AudioPlayer&&) noexcept = default;
AudioPlayer& AudioPlayer::operator=(AudioPlayer&&) noexcept = default;

Status AudioPlayer::open(const AudioFormat&, int) {
  return Status::error(StatusCode::NotImplemented, "audioio built without miniaudio");
}
void AudioPlayer::release() {}
bool AudioPlayer::isOpened() const { return false; }
Status AudioPlayer::write(const AudioBuffer&) {
  return Status::error(StatusCode::NotImplemented, "audioio built without miniaudio");
}
Status AudioPlayer::drain() {
  return Status::error(StatusCode::NotImplemented, "audioio built without miniaudio");
}

Status play(const AudioBuffer&, bool) {
  return Status::error(StatusCode::NotImplemented, "audioio built without miniaudio");
}

AudioCapture::AudioCapture() : impl_(new Impl) {}
AudioCapture::AudioCapture(int) : impl_(new Impl) {}
AudioCapture::~AudioCapture() = default;
AudioCapture::AudioCapture(AudioCapture&&) noexcept = default;
AudioCapture& AudioCapture::operator=(AudioCapture&&) noexcept = default;

Status AudioCapture::open(int, const AudioFormat&) {
  return Status::error(StatusCode::NotImplemented, "audioio built without miniaudio");
}
void AudioCapture::release() {}
bool AudioCapture::isOpened() const { return false; }
Status AudioCapture::read(AudioBuffer&, int) {
  return Status::error(StatusCode::NotImplemented, "audioio built without miniaudio");
}

}  // namespace audioio
}  // namespace oa

#endif
