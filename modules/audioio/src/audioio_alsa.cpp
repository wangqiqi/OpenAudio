#include <oa/audioio/audioio.hpp>

#include "alsa_dyn.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace oa {
namespace audioio {
namespace {

#if defined(__linux__)

Status open_pcm(alsa::snd_pcm_t** pcm, alsa::snd_pcm_stream_t stream, const AudioFormat& format) {
  const auto& api = alsa::load();
  if (!api.ok()) {
    return Status::error(StatusCode::NotImplemented,
                         "audioio: libasound.so.2 not available (install libasound2)");
  }

  const char* device = "default";
  int err = api.snd_pcm_open(pcm, device, stream, 0);
  if (err < 0) {
    return Status::error(StatusCode::IoError,
                         std::string("snd_pcm_open: ") + api.snd_strerror(err));
  }

  err = api.snd_pcm_set_params(*pcm, alsa::SND_PCM_FORMAT_S16_LE, alsa::SND_PCM_ACCESS_RW_INTERLEAVED,
                               static_cast<unsigned>(format.num_channels),
                               static_cast<unsigned>(format.sample_rate), 1, 500000);
  if (err < 0) {
    api.snd_pcm_close(*pcm);
    *pcm = nullptr;
    return Status::error(StatusCode::IoError,
                         std::string("snd_pcm_set_params: ") + api.snd_strerror(err));
  }
  return Status::OK();
}

void float_to_s16(const float* src, std::int16_t* dst, std::size_t n) {
  for (std::size_t i = 0; i < n; ++i) {
    float v = std::max(-1.f, std::min(1.f, src[i]));
    dst[i] = static_cast<std::int16_t>(std::lrintf(v * 32767.f));
  }
}

void s16_to_float(const std::int16_t* src, float* dst, std::size_t n) {
  for (std::size_t i = 0; i < n; ++i) {
    dst[i] = static_cast<float>(src[i]) / 32768.f;
  }
}

#endif

}  // namespace

struct AudioPlayer::Impl {
#if defined(__linux__)
  alsa::snd_pcm_t* pcm = nullptr;
#endif
  AudioFormat format{};
  bool opened = false;
};

struct AudioCapture::Impl {
#if defined(__linux__)
  alsa::snd_pcm_t* pcm = nullptr;
#endif
  AudioFormat format{};
  bool opened = false;
};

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

#if defined(__linux__)
  auto st = open_pcm(&impl_->pcm, alsa::SND_PCM_STREAM_PLAYBACK, format);
  if (!st) {
    return st;
  }
  impl_->opened = true;
  return Status::OK();
#else
  return Status::error(StatusCode::NotImplemented,
                       "AudioPlayer: only Linux ALSA backend is implemented so far");
#endif
}

void AudioPlayer::release() {
  if (!impl_) {
    return;
  }
#if defined(__linux__)
  if (impl_->pcm) {
    const auto& api = alsa::load();
    if (api.ok()) {
      api.snd_pcm_drop(impl_->pcm);
      api.snd_pcm_close(impl_->pcm);
    }
    impl_->pcm = nullptr;
  }
#endif
  impl_->opened = false;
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

#if defined(__linux__)
  const auto& api = alsa::load();
  std::vector<std::int16_t> tmp(buffer.num_samples());
  float_to_s16(buffer.data(), tmp.data(), buffer.num_samples());

  const std::int16_t* src = tmp.data();
  long remaining = buffer.num_frames();
  while (remaining > 0) {
    auto wrote = api.snd_pcm_writei(impl_->pcm, src, static_cast<unsigned long>(remaining));
    if (wrote < 0) {
      if (api.snd_pcm_recover && api.snd_pcm_recover(impl_->pcm, static_cast<int>(wrote), 1) == 0) {
        continue;
      }
      api.snd_pcm_prepare(impl_->pcm);
      continue;
    }
    if (wrote == 0) {
      break;
    }
    src += wrote * impl_->format.num_channels;
    remaining -= wrote;
  }
  return Status::OK();
#else
  return Status::error(StatusCode::NotImplemented, "AudioPlayer::write unsupported platform");
#endif
}

Status AudioPlayer::drain() {
  if (!isOpened()) {
    return Status::error(StatusCode::IoError, "AudioPlayer not open");
  }
#if defined(__linux__)
  const auto& api = alsa::load();
  int err = api.snd_pcm_drain(impl_->pcm);
  if (err < 0) {
    return Status::error(StatusCode::IoError, std::string("snd_pcm_drain: ") + api.snd_strerror(err));
  }
  api.snd_pcm_prepare(impl_->pcm);
  return Status::OK();
#else
  return Status::OK();
#endif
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

#if defined(__linux__)
  auto st = open_pcm(&impl_->pcm, alsa::SND_PCM_STREAM_CAPTURE, format);
  if (!st) {
    return st;
  }
  impl_->opened = true;
  return Status::OK();
#else
  return Status::error(StatusCode::NotImplemented,
                       "AudioCapture: only Linux ALSA backend is implemented so far");
#endif
}

void AudioCapture::release() {
  if (!impl_) {
    return;
  }
#if defined(__linux__)
  if (impl_->pcm) {
    const auto& api = alsa::load();
    if (api.ok()) {
      api.snd_pcm_drop(impl_->pcm);
      api.snd_pcm_close(impl_->pcm);
    }
    impl_->pcm = nullptr;
  }
#endif
  impl_->opened = false;
}

bool AudioCapture::isOpened() const { return impl_ && impl_->opened; }

Status AudioCapture::read(AudioBuffer& out, int max_frames) {
  if (!isOpened()) {
    return Status::error(StatusCode::IoError, "AudioCapture not open");
  }
  const int frames = max_frames > 0 ? max_frames : impl_->format.sample_rate / 10;
  out.resize(frames, impl_->format);

#if defined(__linux__)
  const auto& api = alsa::load();
  std::vector<std::int16_t> tmp(static_cast<std::size_t>(frames) * impl_->format.num_channels);
  long got = api.snd_pcm_readi(impl_->pcm, tmp.data(), static_cast<unsigned long>(frames));
  if (got < 0) {
    if (api.snd_pcm_recover) {
      api.snd_pcm_recover(impl_->pcm, static_cast<int>(got), 1);
    }
    return Status::error(StatusCode::IoError,
                         std::string("snd_pcm_readi: ") + api.snd_strerror(static_cast<int>(got)));
  }
  if (got == 0) {
    return Status::error(StatusCode::IoError, "AudioCapture::read got 0 frames");
  }
  s16_to_float(tmp.data(), out.data(),
               static_cast<std::size_t>(got) * static_cast<std::size_t>(impl_->format.num_channels));
  if (static_cast<int>(got) != frames) {
    out = out.view(0, static_cast<int>(got));
  }
  return Status::OK();
#else
  return Status::error(StatusCode::NotImplemented, "AudioCapture::read unsupported platform");
#endif
}

}  // namespace audioio
}  // namespace oa
