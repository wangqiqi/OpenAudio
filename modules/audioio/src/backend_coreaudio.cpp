#include "backend.hpp"

#include "pcm_convert.hpp"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace oa {
namespace audioio {
namespace {

struct Ring {
  std::vector<float> data;
  std::size_t channels = 1;
  std::size_t capacity_frames = 0;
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
    return write_locked(src, frames);
  }

  /// Non-blocking write for realtime AudioQueue callbacks — never waits on cv_space.
  /// Returns frames accepted (may be 0 if full); excess input is dropped.
  std::size_t try_write(const float* src, std::size_t frames) {
    std::lock_guard<std::mutex> lock(mu);
    if (closed || available >= capacity_frames) {
      return 0;
    }
    return write_locked(src, frames);
  }

  std::size_t write_locked(const float* src, std::size_t frames) {
    const std::size_t n = std::min(frames, capacity_frames - available);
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
    if (n < frames) {
      std::fill(dst + n * channels, dst + frames * channels, 0.f);
    }
    available -= n;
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

class CoreAudioBackend final : public DeviceBackend {
 public:
  const char* name() const override { return "coreaudio"; }

  Status open(BackendKind kind, const AudioFormat& format, int /*device_index*/) override {
    close();
    format_ = format;
    kind_ = kind;
    ring_.init(static_cast<std::size_t>(format.sample_rate) * 2, static_cast<std::size_t>(format.num_channels));

    AudioStreamBasicDescription desc{};
    desc.mSampleRate = format.sample_rate;
    desc.mFormatID = kAudioFormatLinearPCM;
    desc.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked | kAudioFormatFlagsNativeEndian;
    desc.mBytesPerPacket = static_cast<UInt32>(sizeof(float) * format.num_channels);
    desc.mFramesPerPacket = 1;
    desc.mBytesPerFrame = desc.mBytesPerPacket;
    desc.mChannelsPerFrame = static_cast<UInt32>(format.num_channels);
    desc.mBitsPerChannel = 32;

    OSStatus st = noErr;
    if (kind == BackendKind::Playback) {
      st = AudioQueueNewOutput(&desc, &CoreAudioBackend::output_callback, this, nullptr, kCFRunLoopCommonModes,
                               0, &queue_);
    } else {
      st = AudioQueueNewInput(&desc, &CoreAudioBackend::input_callback, this, nullptr, kCFRunLoopCommonModes, 0,
                              &queue_);
    }
    if (st != noErr || !queue_) {
      return Status::error(StatusCode::IoError, "coreaudio: AudioQueueNew failed");
    }

    const UInt32 buffer_frames = static_cast<UInt32>(std::max(256, format.sample_rate / 50));
    const UInt32 buffer_bytes = buffer_frames * desc.mBytesPerFrame;
    for (int i = 0; i < 3; ++i) {
      AudioQueueBufferRef buf = nullptr;
      st = AudioQueueAllocateBuffer(queue_, buffer_bytes, &buf);
      if (st != noErr || !buf) {
        close();
        return Status::error(StatusCode::IoError, "coreaudio: AllocateBuffer failed");
      }
      buf->mAudioDataByteSize = buffer_bytes;
      if (kind == BackendKind::Playback) {
        std::memset(buf->mAudioData, 0, buffer_bytes);
        AudioQueueEnqueueBuffer(queue_, buf, 0, nullptr);
      } else {
        AudioQueueEnqueueBuffer(queue_, buf, 0, nullptr);
      }
      buffers_[i] = buf;
    }

    st = AudioQueueStart(queue_, nullptr);
    if (st != noErr) {
      close();
      return Status::error(StatusCode::IoError, "coreaudio: AudioQueueStart failed");
    }
    open_ = true;
    return Status::OK();
  }

  void close() override {
    if (queue_) {
      ring_.close();
      AudioQueueStop(queue_, true);
      for (auto& b : buffers_) {
        if (b) {
          AudioQueueFreeBuffer(queue_, b);
          b = nullptr;
        }
      }
      AudioQueueDispose(queue_, true);
      queue_ = nullptr;
    }
    open_ = false;
  }

  bool is_open() const override { return open_; }

  Status write(const float* interleaved, int frames, int channels) override {
    if (!open_ || kind_ != BackendKind::Playback) {
      return Status::error(StatusCode::IoError, "coreaudio: not open for playback");
    }
    (void)channels;
    int remaining = frames;
    const float* src = interleaved;
    while (remaining > 0) {
      const std::size_t n = ring_.write(src, static_cast<std::size_t>(remaining));
      if (n == 0) {
        return Status::error(StatusCode::IoError, "coreaudio: write aborted");
      }
      src += n * format_.num_channels;
      remaining -= static_cast<int>(n);
    }
    return Status::OK();
  }

  Status read(float* interleaved, int frames, int channels, int* got_frames) override {
    if (!open_ || kind_ != BackendKind::Capture) {
      return Status::error(StatusCode::IoError, "coreaudio: not open for capture");
    }
    (void)channels;
    std::unique_lock<std::mutex> lock(ring_.mu);
    ring_.cv_data.wait_for(lock, std::chrono::milliseconds(500),
                           [&] { return ring_.available > 0 || ring_.closed; });
    const std::size_t n = std::min(static_cast<std::size_t>(frames), ring_.available);
    for (std::size_t i = 0; i < n; ++i) {
      const std::size_t base = ring_.read_pos * ring_.channels;
      for (std::size_t c = 0; c < ring_.channels; ++c) {
        interleaved[i * ring_.channels + c] = ring_.data[base + c];
      }
      ring_.read_pos = (ring_.read_pos + 1) % ring_.capacity_frames;
    }
    ring_.available -= n;
    ring_.cv_space.notify_all();
    lock.unlock();
    if (got_frames) {
      *got_frames = static_cast<int>(n);
    }
    if (n == 0) {
      return Status::error(StatusCode::IoError, "coreaudio: capture timeout");
    }
    return Status::OK();
  }

  Status drain() override {
    if (!open_) {
      return Status::error(StatusCode::IoError, "coreaudio: not open");
    }
    for (int i = 0; i < 2000; ++i) {
      if (ring_.empty()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        return Status::OK();
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return Status::OK();
  }

 private:
  static void output_callback(void* user, AudioQueueRef /*q*/, AudioQueueBufferRef buf) {
    auto* self = static_cast<CoreAudioBackend*>(user);
    const int frames =
        static_cast<int>(buf->mAudioDataByteSize / (sizeof(float) * self->format_.num_channels));
    auto* dst = reinterpret_cast<float*>(buf->mAudioData);
    self->ring_.read(dst, static_cast<std::size_t>(frames));
    AudioQueueEnqueueBuffer(self->queue_, buf, 0, nullptr);
  }

  static void input_callback(void* user, AudioQueueRef /*q*/, AudioQueueBufferRef buf,
                             const AudioTimeStamp* /*start*/, UInt32 /*inNumPackets*/,
                             const AudioStreamPacketDescription* /*desc*/) {
    auto* self = static_cast<CoreAudioBackend*>(user);
    const int frames =
        static_cast<int>(buf->mAudioDataByteSize / (sizeof(float) * self->format_.num_channels));
    const auto* src = reinterpret_cast<const float*>(buf->mAudioData);
    // Never block the AudioQueue realtime thread if the ring is full (drop overflow).
    (void)self->ring_.try_write(src, static_cast<std::size_t>(frames));
    AudioQueueEnqueueBuffer(self->queue_, buf, 0, nullptr);
  }

  AudioQueueRef queue_ = nullptr;
  AudioQueueBufferRef buffers_[3] = {nullptr, nullptr, nullptr};
  Ring ring_;
  AudioFormat format_{};
  BackendKind kind_ = BackendKind::Playback;
  bool open_ = false;
};

}  // namespace

std::unique_ptr<DeviceBackend> create_native_backend() {
  return std::unique_ptr<DeviceBackend>(new CoreAudioBackend());
}

}  // namespace audioio
}  // namespace oa
