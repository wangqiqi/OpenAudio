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

#ifdef __cplusplus
} /* extern "C" */
#endif
