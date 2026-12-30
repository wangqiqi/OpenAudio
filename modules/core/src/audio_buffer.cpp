#include <oa/core/types.hpp>

#include <algorithm>
#include <stdexcept>

namespace oa {

AudioBuffer::AudioBuffer(int num_frames, AudioFormat format) {
  resize(num_frames, format);
}

void AudioBuffer::resize(int num_frames, AudioFormat format) {
  if (num_frames < 0 || !format.valid()) {
    throw std::invalid_argument("AudioBuffer::resize invalid args");
  }
  format_ = format;
  num_frames_ = num_frames;
  offset_ = 0;
  data_ = std::make_shared<std::vector<float>>(num_samples(), 0.f);
}

AudioBuffer AudioBuffer::adopt(std::vector<float>&& pcm, int num_frames, AudioFormat format,
                               std::size_t offset) {
  if (num_frames < 0 || !format.valid()) {
    throw std::invalid_argument("AudioBuffer::adopt invalid args");
  }
  const std::size_t samples =
      static_cast<std::size_t>(num_frames) * static_cast<std::size_t>(format.num_channels);
  if (offset + samples > pcm.size()) {
    throw std::invalid_argument("AudioBuffer::adopt: pcm too small for the requested region");
  }
  AudioBuffer out;
  out.format_ = format;
  out.num_frames_ = num_frames;
  out.offset_ = offset;
  // Move the accumulation's heap storage into the buffer (O(1) pointer steal,
  // no element copy): this is the whole point — the decode paths no longer
  // hold a second full-size buffer alongside the accumulation.
  out.data_ = std::make_shared<std::vector<float>>(std::move(pcm));
  return out;
}

AudioBuffer AudioBuffer::clone() const {
  AudioBuffer out;
  out.format_ = format_;
  out.num_frames_ = num_frames_;
  out.offset_ = 0;
  out.data_ = std::make_shared<std::vector<float>>(data(), data() + num_samples());
  return out;
}

AudioBuffer AudioBuffer::view(int start_frame, int frame_count) const {
  if (start_frame < 0 || frame_count < 0 || start_frame + frame_count > num_frames_) {
    throw std::invalid_argument("AudioBuffer::view out of range");
  }
  AudioBuffer out;
  out.format_ = format_;
  out.num_frames_ = frame_count;
  const std::size_t offset =
      static_cast<std::size_t>(start_frame) * static_cast<std::size_t>(format_.num_channels);
  out.offset_ = 0;
  out.data_ = std::make_shared<std::vector<float>>(data() + offset, data() + offset + out.num_samples());
  return out;
}

AudioBuffer AudioBuffer::view_shared(int start_frame, int frame_count) const {
  if (start_frame < 0 || frame_count < 0 || start_frame + frame_count > num_frames_) {
    throw std::invalid_argument("AudioBuffer::view_shared out of range");
  }
  AudioBuffer out;
  out.format_ = format_;
  out.num_frames_ = frame_count;
  out.offset_ = offset_ + static_cast<std::size_t>(start_frame) *
                               static_cast<std::size_t>(format_.num_channels);
  out.data_ = data_;
  return out;
}

void AudioBuffer::apply_gain(float gain) {
  float* p = data();
  const std::size_t n = num_samples();
  for (std::size_t i = 0; i < n; ++i) {
    p[i] *= gain;
  }
}

Image::Image(int width, int height, int channels) {
  if (width <= 0 || height <= 0 || (channels != 1 && channels != 3 && channels != 4)) {
    throw std::invalid_argument("Image invalid size/channels");
  }
  width_ = width;
  height_ = height;
  channels_ = channels;
  data_.assign(static_cast<std::size_t>(width) * height * channels, 0);
}

void Image::fill(std::uint8_t r, std::uint8_t g, std::uint8_t b) {
  if (channels_ < 3) {
    std::fill(data_.begin(), data_.end(), r);
    return;
  }
  for (int i = 0; i < width_ * height_; ++i) {
    data_[static_cast<std::size_t>(i) * channels_ + 0] = r;
    data_[static_cast<std::size_t>(i) * channels_ + 1] = g;
    data_[static_cast<std::size_t>(i) * channels_ + 2] = b;
  }
}

}  // namespace oa
