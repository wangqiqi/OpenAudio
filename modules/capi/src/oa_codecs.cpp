#include <oa/capi/oa_codecs.h>

#include "capi_internal.hpp"

#include <oa/audiocodecs/audiocodecs.hpp>

extern "C" {

oa_status oa_read_wav(const char* path, oa_audio** out_audio) {
  if (!path || !out_audio) {
    return oa::capi::invalid_arg("oa_read_wav: null");
  }
  *out_audio = nullptr;
  OA_CAPI_TRY_STAT({
    auto loaded = oa::audiocodecs::read(path);
    if (!loaded) {
      return oa::capi::from_status(loaded.status());
    }
    auto* audio = new oa_audio;
    audio->buffer = std::move(*loaded);
    *out_audio = audio;
    return oa::capi::make_ok();
  });
}

oa_status oa_write_wav(const char* path, const oa_audio* audio) {
  if (!path || !audio) {
    return oa::capi::invalid_arg("oa_write_wav: null");
  }
  OA_CAPI_TRY_STAT({
    return oa::capi::from_status(oa::audiocodecs::write(path, audio->buffer));
  });
}

oa_status oa_write_wav_bits(const char* path, const oa_audio* audio, int bits_per_sample) {
  if (!path || !audio) {
    return oa::capi::invalid_arg("oa_write_wav_bits: null");
  }
  OA_CAPI_TRY_STAT({
    oa::audiocodecs::EncodeParams params;
    params.bits_per_sample = bits_per_sample;
    return oa::capi::from_status(oa::audiocodecs::write(path, audio->buffer, params));
  });
}

}  // extern "C"
