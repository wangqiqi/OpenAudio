#pragma once

/**
 * Buffer operations via C API (audio counterparts of image arithmetic and
 * channel transforms). Unless documented, results are NOT saturated to
 * [-1, 1]; use oa_ops_clip explicitly.
 *
 * Every function returns a NEW owned handle on success and NULL on invalid
 * input (layout mismatch, empty input, unsupported arguments) — free with
 * oa_audio_destroy. Both inputs must be non-NULL where two are taken.
 */

#include <oa/capi/oa_audio.h>

#ifdef __cplusplus
extern "C" {
#endif

OA_API oa_audio* oa_ops_add(const oa_audio* a, const oa_audio* b);
OA_API oa_audio* oa_ops_mix_weighted(const oa_audio* a, float weight_a, const oa_audio* b,
                                     float weight_b);
OA_API oa_audio* oa_ops_concat(const oa_audio* a, const oa_audio* b);
OA_API oa_audio* oa_ops_reverse(const oa_audio* a);
OA_API oa_audio* oa_ops_pad(const oa_audio* a, int head_frames, int tail_frames);
OA_API oa_audio* oa_ops_clip(const oa_audio* a, float lo, float hi);
OA_API oa_audio* oa_ops_normalize_peak(const oa_audio* a, float target);
OA_API oa_audio* oa_ops_normalize_rms(const oa_audio* a, float target_rms);
OA_API oa_audio* oa_ops_quantize(const oa_audio* a, int bits); /* 8/16/24/32 */
OA_API oa_audio* oa_ops_convert_channels(const oa_audio* a, int target_channels);
OA_API oa_audio* oa_ops_swap_stereo(const oa_audio* a);

#ifdef __cplusplus
} /* extern "C" */
#endif
