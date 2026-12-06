#pragma once

#include <oa/core/core.hpp>

#include <memory>

namespace oa {
namespace audioio {

/// Device capture — OpenCV VideoCapture analogue.
class AudioCapture {
 public:
  AudioCapture();
  explicit AudioCapture(int device_index);
  ~AudioCapture();

  AudioCapture(const AudioCapture&) = delete;
  AudioCapture& operator=(const AudioCapture&) = delete;
  AudioCapture(AudioCapture&&) noexcept;
  AudioCapture& operator=(AudioCapture&&) noexcept;

  Status open(int device_index = 0, const AudioFormat& format = AudioFormat{16000, 1});
  void release();
  bool isOpened() const;

  /// Read up to `max_frames` (0 => backend default chunk). Appends/replaces into `out`.
  Status read(AudioBuffer& out, int max_frames = 0);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

/// Device playback — write PCM chunks to the default (or indexed) output device.
class AudioPlayer {
 public:
  AudioPlayer();
  ~AudioPlayer();

  AudioPlayer(const AudioPlayer&) = delete;
  AudioPlayer& operator=(const AudioPlayer&) = delete;
  AudioPlayer(AudioPlayer&&) noexcept;
  AudioPlayer& operator=(AudioPlayer&&) noexcept;

  Status open(const AudioFormat& format, int device_index = -1);
  void release();
  bool isOpened() const;

  Status write(const AudioBuffer& buffer);

  /// Block until the queued audio has drained (best-effort).
  Status drain();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

/// One-shot convenience: open default device and play the entire buffer.
/// When `block` is true, waits until hardware drain completes.
/// When `block` is false, returns after queueing playback on a detached thread that owns
/// the device until drain finishes (best-effort; process exit may cut audio short).
Status play(const AudioBuffer& buffer, bool block = true);

}  // namespace audioio
}  // namespace oa
