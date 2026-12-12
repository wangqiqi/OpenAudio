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

/* --- Spectral VAD (level + periodicity) --- */

typedef struct oa_spectral_vad_options {
  int n_fft;                 /* default 512 if <= 0 */
  int hop_length;            /* default 160 if <= 0 */
  float noise_percentile;    /* default 0.1f if <= 0 */
  float level_threshold_db;  /* default 8 if <= 0 */
  float periodicity_min;     /* default 0.5f if <= 0 */
  float strong_level_db;     /* default 20 if <= 0 */
  float fmin;                /* default 80 if <= 0 */
  float fmax;                /* default 400 if <= 0 */
  int hangover_frames;       /* default 5 if < 0 */
} oa_spectral_vad_options;

typedef struct oa_spectral_vad_result {
  unsigned char* speech; /* 0/1 per frame; owned — oa_spectral_vad_result_free */
  float* level_db;       /* per frame; owned — oa_spectral_vad_result_free */
  float* periodicity;    /* [0,1] per frame; owned — oa_spectral_vad_result_free */
  int n_frames;
  int hop_length;
  int frame_length;
  int sample_rate;
  float noise_db;
} oa_spectral_vad_result;

OA_API void oa_spectral_vad_options_default(oa_spectral_vad_options* opt);

/**
 * VAD on frame level plus spectral periodicity; rejects loud noise-like
 * frames an energy gate accepts, at the cost of needing noise-only frames
 * for the floor. On success fills out (caller must
 * oa_spectral_vad_result_free). out must be zero-initialized.
 */
OA_API oa_status oa_vad_spectral(const oa_audio* audio, const oa_spectral_vad_options* opt,
                                 oa_spectral_vad_result* out);

OA_API void oa_spectral_vad_result_free(oa_spectral_vad_result* vad);

/** speechSegments() for oa_vad_spectral() results; *out_segments freed with oa_free. */
OA_API oa_status oa_speech_segments_spectral(const oa_spectral_vad_result* vad,
                                             int min_speech_frames, int pad_frames,
                                             oa_time_segment** out_segments, int* out_count);

/* --- Blind SNR --- */

typedef struct oa_snr_options {
  int frame_length;        /* default 400 if <= 0 */
  int hop_length;          /* default 160 if <= 0 */
  float noise_percentile;  /* default 0.1f if <= 0 */
  float signal_percentile; /* default 0.95f if <= 0 */
} oa_snr_options;

typedef struct oa_snr_result {
  double snr_db;
  double signal_db;
  double noise_db;
  float* frame_db; /* level of every frame, dBFS; owned — oa_snr_result_free */
  int n_frames;
} oa_snr_result;

OA_API void oa_snr_options_default(oa_snr_options* opt);

/**
 * Blind SNR from the spread of short-time frame levels; needs pauses and
 * signal stretches to be meaningful. On success fills out (caller must
 * oa_snr_result_free). out must be zero-initialized.
 */
OA_API oa_status oa_estimate_snr(const oa_audio* audio, const oa_snr_options* opt,
                                 oa_snr_result* out);

OA_API void oa_snr_result_free(oa_snr_result* r);

/* --- Silence / non-silence segmentation --- */

typedef struct oa_silence_options {
  int frame_length; /* default 400 if <= 0 */
  int hop_length;   /* default 160 if <= 0 */
  float top_db;     /* default 60 if <= 0 */
} oa_silence_options;

OA_API void oa_silence_options_default(oa_silence_options* opt);

/**
 * Spans within top_db of the loudest frame, merged into time segments.
 * *out_segments is heap-allocated (oa_free); *out_count set.
 */
OA_API oa_status oa_nonsilent_segments(const oa_audio* audio, const oa_silence_options* opt,
                                       oa_time_segment** out_segments, int* out_count);

/* --- Onset detection --- */

typedef struct oa_onset_options {
  int n_fft;      /* default 512 if <= 0 */
  int hop_length; /* default 160 if <= 0 */
  int n_mels;     /* default 40 if <= 0 */
  float delta;    /* default 3 if <= 0 */
  int pre_max;    /* default 3 if <= 0 */
  int post_max;   /* default 3 if <= 0 */
  int pre_avg;    /* default 10 if <= 0 */
  int post_avg;   /* default 10 if <= 0 */
  int wait;       /* default 3 if <= 0 */
} oa_onset_options;

OA_API void oa_onset_options_default(oa_onset_options* opt);

/**
 * Onset times (seconds) from per-band level rises in the log-mel
 * spectrogram. *out_times is heap-allocated (oa_free); *out_count set.
 */
OA_API oa_status oa_detect_onsets(const oa_audio* audio, const oa_onset_options* opt,
                                  double** out_times, int* out_count);

#ifdef __cplusplus
} /* extern "C" */
#endif