#pragma once

/**
 * File codecs via C API. `oa_read_wav` is format-dispatched: it decodes any
 * container the audiocodecs reader supports (WAV, plus MP3/OGG in the default
 * build and FLAC/Opus behind WITH_*), selected by extension then magic bytes.
 * The name is kept for ABI stability.
 */

#include <oa/capi/oa_audio.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Read audio (format-dispatched: WAV/MP3/OGG/...) into a new oa_audio
 *  (caller destroys). Named `oa_read_wav` for ABI stability; it is not WAV-only. */
OA_API oa_status oa_read_wav(const char* path, oa_audio** out_audio);

/** Write WAV (16-bit PCM by default). */
OA_API oa_status oa_write_wav(const char* path, const oa_audio* audio);

/** Write WAV at an explicit width: 16 / 24 (PCM) or 32 (float). */
OA_API oa_status oa_write_wav_bits(const char* path, const oa_audio* audio, int bits_per_sample);

#ifdef __cplusplus
} /* extern "C" */
#endif
