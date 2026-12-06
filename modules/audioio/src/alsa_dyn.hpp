#pragma once

// Minimal ALSA PCM ABI for runtime dlopen — no alsa-dev headers required at build time.
// Loaded from libasound.so.2 when present.

namespace oa {
namespace audioio {
namespace alsa {

using snd_pcm_t = struct _snd_pcm;
using snd_pcm_sframes_t = long;

enum snd_pcm_stream_t {
  SND_PCM_STREAM_PLAYBACK = 0,
  SND_PCM_STREAM_CAPTURE = 1,
};

enum snd_pcm_format_t {
  // From asoundlib — S16_LE is the most widely supported device format.
  SND_PCM_FORMAT_S16_LE = 2,
};

enum snd_pcm_access_t {
  SND_PCM_ACCESS_RW_INTERLEAVED = 3,
};

struct Api {
  void* handle = nullptr;

  int (*snd_pcm_open)(snd_pcm_t** pcm, const char* name, snd_pcm_stream_t stream, int mode) = nullptr;
  int (*snd_pcm_close)(snd_pcm_t* pcm) = nullptr;
  int (*snd_pcm_set_params)(snd_pcm_t* pcm, snd_pcm_format_t format, snd_pcm_access_t access,
                            unsigned int channels, unsigned int rate, int soft_resample,
                            unsigned int latency) = nullptr;
  snd_pcm_sframes_t (*snd_pcm_writei)(snd_pcm_t* pcm, const void* buffer, unsigned long size) = nullptr;
  snd_pcm_sframes_t (*snd_pcm_readi)(snd_pcm_t* pcm, void* buffer, unsigned long size) = nullptr;
  int (*snd_pcm_drain)(snd_pcm_t* pcm) = nullptr;
  int (*snd_pcm_prepare)(snd_pcm_t* pcm) = nullptr;
  int (*snd_pcm_drop)(snd_pcm_t* pcm) = nullptr;
  int (*snd_pcm_recover)(snd_pcm_t* pcm, int err, int silent) = nullptr;
  const char* (*snd_strerror)(int errnum) = nullptr;

  bool ok() const {
    return handle && snd_pcm_open && snd_pcm_close && snd_pcm_set_params && snd_pcm_writei &&
           snd_pcm_readi && snd_pcm_drain && snd_pcm_prepare && snd_strerror;
  }
};

const Api& load();

}  // namespace alsa
}  // namespace audioio
}  // namespace oa
