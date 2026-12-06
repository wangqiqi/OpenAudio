#include "backend.hpp"

#include "alsa_dyn.hpp"
#include "pcm_convert.hpp"

#include <string>
#include <vector>

namespace oa {
namespace audioio {
namespace {

class AlsaBackend final : public DeviceBackend {
 public:
  const char* name() const override { return "alsa"; }

  Status open(BackendKind kind, const AudioFormat& format, int /*device_index*/) override {
    close();
    const auto& api = alsa::load();
    if (!api.ok()) {
      return Status::error(StatusCode::NotImplemented,
                           "audioio/alsa: libasound.so.2 not available (install libasound2)");
    }

    const auto stream = (kind == BackendKind::Playback) ? alsa::SND_PCM_STREAM_PLAYBACK
                                                        : alsa::SND_PCM_STREAM_CAPTURE;
    int err = api.snd_pcm_open(&pcm_, "default", stream, 0);
    if (err < 0) {
      return Status::error(StatusCode::IoError,
                           std::string("snd_pcm_open: ") + api.snd_strerror(err));
    }

    err = api.snd_pcm_set_params(pcm_, alsa::SND_PCM_FORMAT_S16_LE, alsa::SND_PCM_ACCESS_RW_INTERLEAVED,
                                 static_cast<unsigned>(format.num_channels),
                                 static_cast<unsigned>(format.sample_rate), 1, 500000);
    if (err < 0) {
      api.snd_pcm_close(pcm_);
      pcm_ = nullptr;
      return Status::error(StatusCode::IoError,
                           std::string("snd_pcm_set_params: ") + api.snd_strerror(err));
    }
    format_ = format;
    kind_ = kind;
    return Status::OK();
  }

  void close() override {
    if (!pcm_) {
      return;
    }
    const auto& api = alsa::load();
    if (api.ok()) {
      api.snd_pcm_drop(pcm_);
      api.snd_pcm_close(pcm_);
    }
    pcm_ = nullptr;
  }

  bool is_open() const override { return pcm_ != nullptr; }

  Status write(const float* interleaved, int frames, int channels) override {
    if (!pcm_ || kind_ != BackendKind::Playback) {
      return Status::error(StatusCode::IoError, "alsa: not open for playback");
    }
    const auto& api = alsa::load();
    std::vector<std::int16_t> tmp(static_cast<std::size_t>(frames) * channels);
    float_to_s16(interleaved, tmp.data(), tmp.size());

    const std::int16_t* src = tmp.data();
    long remaining = frames;
    int soft_errors = 0;
    constexpr int kMaxSoftErrors = 8;
    while (remaining > 0) {
      auto wrote = api.snd_pcm_writei(pcm_, src, static_cast<unsigned long>(remaining));
      if (wrote < 0) {
        if (api.snd_pcm_recover && api.snd_pcm_recover(pcm_, static_cast<int>(wrote), 1) == 0) {
          continue;
        }
        ++soft_errors;
        if (soft_errors > kMaxSoftErrors) {
          return Status::error(StatusCode::IoError,
                               std::string("snd_pcm_writei: ") +
                                   api.snd_strerror(static_cast<int>(wrote)));
        }
        const int prep = api.snd_pcm_prepare(pcm_);
        if (prep < 0) {
          return Status::error(StatusCode::IoError,
                               std::string("snd_pcm_prepare: ") + api.snd_strerror(prep));
        }
        continue;
      }
      if (wrote == 0) {
        return Status::error(StatusCode::IoError, "alsa: snd_pcm_writei wrote 0 frames");
      }
      soft_errors = 0;
      src += wrote * channels;
      remaining -= wrote;
    }
    return Status::OK();
  }

  Status read(float* interleaved, int frames, int channels, int* got_frames) override {
    if (!pcm_ || kind_ != BackendKind::Capture) {
      return Status::error(StatusCode::IoError, "alsa: not open for capture");
    }
    const auto& api = alsa::load();
    std::vector<std::int16_t> tmp(static_cast<std::size_t>(frames) * channels);
    long got = api.snd_pcm_readi(pcm_, tmp.data(), static_cast<unsigned long>(frames));
    if (got < 0) {
      if (api.snd_pcm_recover) {
        api.snd_pcm_recover(pcm_, static_cast<int>(got), 1);
      }
      return Status::error(StatusCode::IoError,
                           std::string("snd_pcm_readi: ") + api.snd_strerror(static_cast<int>(got)));
    }
    s16_to_float(tmp.data(), interleaved, static_cast<std::size_t>(got) * channels);
    if (got_frames) {
      *got_frames = static_cast<int>(got);
    }
    return Status::OK();
  }

  Status drain() override {
    if (!pcm_) {
      return Status::error(StatusCode::IoError, "alsa: not open");
    }
    const auto& api = alsa::load();
    int err = api.snd_pcm_drain(pcm_);
    if (err < 0) {
      return Status::error(StatusCode::IoError, std::string("snd_pcm_drain: ") + api.snd_strerror(err));
    }
    api.snd_pcm_prepare(pcm_);
    return Status::OK();
  }

 private:
  alsa::snd_pcm_t* pcm_ = nullptr;
  AudioFormat format_{};
  BackendKind kind_ = BackendKind::Playback;
};

}  // namespace

std::unique_ptr<DeviceBackend> create_native_backend() {
  return std::unique_ptr<DeviceBackend>(new AlsaBackend());
}

}  // namespace audioio
}  // namespace oa
