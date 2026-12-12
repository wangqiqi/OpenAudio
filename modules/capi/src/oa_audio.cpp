#include <oa/capi/oa_audio.h>

#include "capi_internal.hpp"

#include <oa/dsp/resample.hpp>

#include <new>
#include <utility>

extern "C" {

oa_audio* oa_audio_create(int sample_rate, int num_channels, int num_frames) {
  if (sample_rate <= 0 || num_channels <= 0 || num_frames < 0) {
    return nullptr;
  }
  try {
    auto* audio = new oa_audio;
    audio->buffer = oa::AudioBuffer(num_frames, oa::AudioFormat{sample_rate, num_channels});
    return audio;
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
}

void oa_audio_destroy(oa_audio* audio) { delete audio; }

oa_audio* oa_audio_clone(const oa_audio* audio) {
  if (!audio) {
    return nullptr;
  }
  try {
    auto* out = new oa_audio;
    out->buffer = audio->buffer.clone();
    return out;
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
}

oa_audio* oa_audio_resample(const oa_audio* audio, int target_sample_rate) {
  if (!audio) {
    return nullptr;
  }
  try {
    auto resampled = oa::dsp::resample(audio->buffer, target_sample_rate);
    if (!resampled.ok()) {
      return nullptr;
    }
    auto* out = new oa_audio;
    out->buffer = std::move(*resampled);
    return out;
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
}

oa_status oa_audio_get_info(const oa_audio* audio, oa_audio_info* out) {
  if (!audio || !out) {
    return oa::capi::invalid_arg("oa_audio_get_info: null");
  }
  out->sample_rate = audio->buffer.sample_rate();
  out->num_channels = audio->buffer.num_channels();
  out->num_frames = audio->buffer.num_frames();
  return oa::capi::make_ok();
}

float* oa_audio_data(oa_audio* audio) {
  return audio ? audio->buffer.data() : nullptr;
}

const float* oa_audio_data_const(const oa_audio* audio) {
  return audio ? audio->buffer.data() : nullptr;
}

int oa_audio_num_samples(const oa_audio* audio) {
  if (!audio) {
    return 0;
  }
  return static_cast<int>(audio->buffer.num_samples());
}

}  // extern "C"
