#include <oa/capi/oa_codecs.h>

#include "capi_internal.hpp"

#include <oa/audiocodecs/audiocodecs.hpp>

extern "C" {

oa_status oa_read_wav(const char* path, oa_audio** out_audio) {
  if (!path || !out_audio) {
    return oa::capi::invalid_arg("oa_read_wav: null");
  }
  *out_audio = nullptr;
  auto loaded = oa::audiocodecs::read(path);
  if (!loaded) {
    return oa::capi::from_status(loaded.status());
  }
  try {
    auto* audio = new oa_audio;
    audio->buffer = std::move(*loaded);
    *out_audio = audio;
    return oa::capi::make_ok();
  } catch (const std::bad_alloc&) {
    return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
  }
}

oa_status oa_write_wav(const char* path, const oa_audio* audio) {
  if (!path || !audio) {
    return oa::capi::invalid_arg("oa_write_wav: null");
  }
  auto st = oa::audiocodecs::write(path, audio->buffer);
  return oa::capi::from_status(st);
}

oa_status oa_write_wav_bits(const char* path, const oa_audio* audio, int bits_per_sample) {
  if (!path || !audio) {
    return oa::capi::invalid_arg("oa_write_wav_bits: null");
  }
  oa::audiocodecs::EncodeParams params;
  params.bits_per_sample = bits_per_sample;
  auto st = oa::audiocodecs::write(path, audio->buffer, params);
  return oa::capi::from_status(st);
}

}  // extern "C"
