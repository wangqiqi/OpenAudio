#pragma once

/**
 * Opaque float32 interleaved PCM buffer (≈ [-1, 1]).
 */

#include <oa/capi/oa_status.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct oa_audio oa_audio;

typedef struct oa_audio_info {
  int sample_rate;
  int num_channels;
  int num_frames;
} oa_audio_info;

OA_API oa_audio* oa_audio_create(int sample_rate, int num_channels, int num_frames);
OA_API void oa_audio_destroy(oa_audio* audio);

/** Independent deep copy of the samples and format (AudioBuffer::clone). */
OA_API oa_audio* oa_audio_clone(const oa_audio* audio);

/**
 * Anti-aliased resample (dsp::resample). Returns a new owned handle on
 * success, NULL on invalid input / allocation failure.
 */
OA_API oa_audio* oa_audio_resample(const oa_audio* audio, int target_sample_rate);

OA_API oa_status oa_audio_get_info(const oa_audio* audio, oa_audio_info* out);
/** Pointer to interleaved float samples; valid until destroy. */
OA_API float* oa_audio_data(oa_audio* audio);
OA_API const float* oa_audio_data_const(const oa_audio* audio);
/** Total interleaved sample count; saturates at INT_MAX instead of
 *  wrapping negative for buffers past ~2^31 samples (the return type is
 *  int by ABI, so saturation preserves "non-negative = valid"). */
OA_API int oa_audio_num_samples(const oa_audio* audio);

#ifdef __cplusplus
} /* extern "C" */
#endif
