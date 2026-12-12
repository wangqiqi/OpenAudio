#pragma once

/**
 * File codecs (WAV) via C API.
 */

#include <oa/capi/oa_audio.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Read WAV into a new oa_audio (caller destroys). */
OA_API oa_status oa_read_wav(const char* path, oa_audio** out_audio);

/** Write WAV (16-bit PCM by default). */
OA_API oa_status oa_write_wav(const char* path, const oa_audio* audio);

/** Write WAV at an explicit width: 16 / 24 (PCM) or 32 (float). */
OA_API oa_status oa_write_wav_bits(const char* path, const oa_audio* audio, int bits_per_sample);

#ifdef __cplusplus
} /* extern "C" */
#endif
