#pragma once

/**
 * Analysis (VAD / speech segments) via C API.
 */

#include <oa/capi/oa_audio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct oa_vad_options {
  int frame_length;          /* default 400 if <= 0 */
  int hop_length;            /* default 160 if <= 0 */
  float energy_threshold;    /* default 0.01f if < 0 */
  int adaptive;              /* nonzero = adaptive threshold */
  float adaptive_percentile; /* default 0.2f if < 0 */
  int use_zcr;
  float zcr_max;
} oa_vad_options;

typedef struct oa_vad_result {
  unsigned char* speech; /* 0/1 per frame; owned — oa_free */
  float* energy;         /* RMS per frame; owned — oa_free */
  int n_frames;
  int hop_length;
  int frame_length;
  int sample_rate;
} oa_vad_result;

typedef struct oa_time_segment {
  double start_sec;
  double end_sec;
} oa_time_segment;

typedef struct oa_pitch_options {
  int frame_length;        /* default 640 if <= 0 */
  int hop_length;          /* default 160 if <= 0 */
  float fmin;              /* default 80 if <= 0 */
  float fmax;              /* default 400 if <= 0 */
  float clarity_threshold; /* default 0.35 if <= 0 */
} oa_pitch_options;

typedef struct oa_pitch_result {
  float* f0_hz;   /* per frame; 0 => unvoiced; owned — oa_pitch_result_free */
  float* clarity; /* [0,1]-ish peak strength; owned — oa_pitch_result_free */
  int n_frames;
  int hop_length;
  int frame_length;
  int sample_rate;
} oa_pitch_result;

OA_API void oa_pitch_options_default(oa_pitch_options* opt);

/**
 * Frame-wise F0 via normalized autocorrelation (FFT-based).
 * On success fills out (caller must oa_pitch_result_free).
 * out must be zero-initialized.
 */
OA_API oa_status oa_pitch_f0(const oa_audio* audio, const oa_pitch_options* opt,
                             oa_pitch_result* out);

OA_API void oa_pitch_result_free(oa_pitch_result* pitch);

OA_API void oa_vad_options_default(oa_vad_options* opt);

/**
 * Energy VAD. On success fills out (caller must oa_vad_result_free).
 * out must be zero-initialized.
 */
OA_API oa_status oa_vad_energy(const oa_audio* audio, const oa_vad_options* opt, oa_vad_result* out);

OA_API void oa_vad_result_free(oa_vad_result* vad);

/**
 * Merge speech frames into time segments.
 * On success *out_segments is heap-allocated (oa_free); *out_count set.
 */
OA_API oa_status oa_speech_segments(const oa_vad_result* vad, int min_speech_frames, int pad_frames,
                                    oa_time_segment** out_segments, int* out_count);

#ifdef __cplusplus
} /* extern "C" */
#endif
