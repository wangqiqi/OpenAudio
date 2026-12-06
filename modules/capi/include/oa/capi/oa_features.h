#pragma once

/**
 * Feature extraction via C API (Mel skeleton).
 */

#include <oa/capi/oa_audio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct oa_mel_options {
  int n_fft;       /* default 512 if <= 0 */
  int hop_length;  /* default 160 if <= 0 */
  int n_mels;      /* default 80 if <= 0 */
  int log_mel;     /* nonzero = log mel */
} oa_mel_options;

typedef struct oa_mel {
  float* data; /* row-major [n_frames * n_mels], owned; free with oa_free */
  int n_frames;
  int n_mels;
} oa_mel;

/** Fill defaults when fields are <= 0 / unset. */
OA_API void oa_mel_options_default(oa_mel_options* opt);

/**
 * Compute Mel spectrogram. On success, out->data is heap-allocated (oa_free).
 * out must be zero-initialized by caller.
 */
OA_API oa_status oa_mel_spectrogram(const oa_audio* audio, const oa_mel_options* opt, oa_mel* out);

OA_API void oa_mel_free(oa_mel* mel);

#ifdef __cplusplus
} /* extern "C" */
#endif
