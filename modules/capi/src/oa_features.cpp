#include <oa/capi/oa_features.h>

#include "capi_internal.hpp"

#include <oa/features/features.hpp>

#include <cstdlib>
#include <cstring>

extern "C" {

void oa_mel_options_default(oa_mel_options* opt) {
  if (!opt) {
    return;
  }
  opt->n_fft = 512;
  opt->hop_length = 160;
  opt->n_mels = 80;
  opt->log_mel = 1;
}

oa_status oa_mel_spectrogram(const oa_audio* audio, const oa_mel_options* opt, oa_mel* out) {
  if (!audio || !out) {
    return oa::capi::invalid_arg("oa_mel_spectrogram: null");
  }
  out->data = nullptr;
  out->n_frames = 0;
  out->n_mels = 0;

  oa::features::MelOptions mopt;
  if (opt) {
    mopt.n_fft = opt->n_fft > 0 ? opt->n_fft : 512;
    mopt.hop_length = opt->hop_length > 0 ? opt->hop_length : 160;
    mopt.n_mels = opt->n_mels > 0 ? opt->n_mels : 80;
    mopt.log_mel = opt->log_mel != 0;
  }

  auto mel = oa::features::melSpectrogram(audio->buffer, mopt);
  if (!mel) {
    return oa::capi::from_status(mel.status());
  }

  const std::size_t n = mel->data.size();
  float* buf = static_cast<float*>(std::malloc(n * sizeof(float)));
  if (!buf) {
    return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
  }
  std::memcpy(buf, mel->data.data(), n * sizeof(float));
  out->data = buf;
  out->n_frames = mel->n_frames;
  out->n_mels = mel->n_bins;
  return oa::capi::make_ok();
}

void oa_mel_free(oa_mel* mel) {
  if (!mel) {
    return;
  }
  oa_free(mel->data);
  mel->data = nullptr;
  mel->n_frames = 0;
  mel->n_mels = 0;
}

}  // extern "C"
