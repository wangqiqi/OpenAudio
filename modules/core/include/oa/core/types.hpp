#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace oa {

struct Size {
  int width = 0;
  int height = 0;

  Size() = default;
  Size(int w, int h) : width(w), height(h) {}
};

struct AudioFormat {
  int sample_rate = 16000;
  int num_channels = 1;

  bool valid() const { return sample_rate > 0 && num_channels > 0; }
};

/// Contiguous float32 interleaved PCM in approximately [-1, 1].
///
/// Copying mirrors cv::Mat: copies share storage (a Mat-style ROI); use
/// clone() for an explicit deep copy and view_shared() for a slice.
class AudioBuffer {
 public:
  AudioBuffer() = default;
  AudioBuffer(int num_frames, AudioFormat format);

  int num_frames() const { return num_frames_; }
  int num_channels() const { return format_.num_channels; }
  int sample_rate() const { return format_.sample_rate; }
  const AudioFormat& format() const { return format_; }

  std::size_t num_samples() const {
    return static_cast<std::size_t>(num_frames_) * static_cast<std::size_t>(format_.num_channels);
  }

  float* data() { return data_ ? data_->data() + offset_ : nullptr; }
  const float* data() const { return data_ ? data_->data() + offset_ : nullptr; }

  bool empty() const { return num_frames_ <= 0 || !data_ || data_->empty(); }

  /// Deep copy of the full buffer.
  AudioBuffer clone() const;

  /// Deep-copied slice of [start_frame, start_frame + frame_count).
  /// Independent storage — mutating the result does not affect the parent.
  AudioBuffer view(int start_frame, int frame_count) const;

  /// Shared-storage slice of [start_frame, start_frame + frame_count) —
  /// a Mat-style ROI: writes through the view are visible to the parent
  /// and vice versa.
  AudioBuffer view_shared(int start_frame, int frame_count) const;

  void set_format(AudioFormat format) { format_ = format; }
  void resize(int num_frames, AudioFormat format);

  /// Construct by stealing decoded PCM (SPRINT-013). The vector's heap storage
  /// is moved in O(1) instead of memcpy'd into a freshly allocated buffer, so
  /// the accumulate-then-copy decode paths no longer hold the accumulation and
  /// the output at the same time (the ~2.5xS -> ~1.5xS double-peak fix).
  /// `offset` skips a leading region (e.g. Opus pre-skip); the requested
  /// [offset, offset + num_samples) must lie within `pcm`, otherwise
  /// invalid_argument (programming-error style, mirroring resize). The result
  /// may retain size/capacity beyond num_samples() — the moved vector's growth
  /// residual (<=2x) — which is invisible through the API; we deliberately do
  /// not shrink_to_fit, whose realloc-copy would recreate the transient this
  /// avoids.
  static AudioBuffer adopt(std::vector<float>&& pcm, int num_frames, AudioFormat format,
                           std::size_t offset = 0);

  /// Gain in linear scale.
  void apply_gain(float gain);

 private:
  AudioFormat format_{};
  int num_frames_ = 0;
  std::size_t offset_ = 0;
  std::shared_ptr<std::vector<float>> data_;
};

/// Row-major spectrogram / feature map [n_frames, n_bins].
struct Spectrogram {
  std::vector<float> data;
  int n_frames = 0;
  int n_bins = 0;
  AudioFormat source_format{};
  int hop_length = 0;
  int n_fft = 0;

  float* ptr() { return data.empty() ? nullptr : data.data(); }
  const float* ptr() const { return data.empty() ? nullptr : data.data(); }

  float& at(int frame, int bin) { return data[static_cast<std::size_t>(frame) * n_bins + bin]; }
  float at(int frame, int bin) const {
    return data[static_cast<std::size_t>(frame) * n_bins + bin];
  }
};

/// Simple 8-bit RGB image for highgui / visualization (HWC, interleaved RGB).
class Image {
 public:
  Image() = default;
  Image(int width, int height, int channels = 3);

  int width() const { return width_; }
  int height() const { return height_; }
  int channels() const { return channels_; }
  Size size() const { return Size{width_, height_}; }

  std::uint8_t* data() { return data_.empty() ? nullptr : data_.data(); }
  const std::uint8_t* data() const { return data_.empty() ? nullptr : data_.data(); }

  bool empty() const { return width_ <= 0 || height_ <= 0 || data_.empty(); }

  void fill(std::uint8_t r, std::uint8_t g, std::uint8_t b);

 private:
  int width_ = 0;
  int height_ = 0;
  int channels_ = 3;
  std::vector<std::uint8_t> data_;
};

}  // namespace oa
