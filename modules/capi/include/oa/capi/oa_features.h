#pragma once

/**
 * Feature extraction via C API (Mel skeleton).
 */

#include <oa/capi/oa_audio.h>
#include <oa/capi/oa_dsp.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct oa_mel_options {
  int n_fft;       /* default 512 if <= 0 */
  int hop_length;  /* default 160 if <= 0 */
  int n_mels;      /* default 80 if <= 0 */
  int log_mel;     /* nonzero = log mel */
  /* Extended options (append-only ABI); the oa_mel_options_default filler
   * sets them, a zeroed struct means: win_length 0 => n_fft, Hann window,
   * no center padding, fmin 0, fmax 0 => sample_rate/2, power off. */
  int win_length;  /* 0 => n_fft */
  int window;      /* oa_window_type */
  int center;      /* nonzero = center padding */
  float fmin;      /* default 0 if <= 0 */
  float fmax;      /* default sample_rate/2 if <= 0 */
  int power;       /* nonzero = power spectrogram before mel */
} oa_mel_options;

typedef struct oa_mel {
  float* data; /* row-major [n_frames * n_mels], owned; free with oa_free */
  int n_frames;
  int n_mels;
} oa_mel;

/* --- MFCC --- */

typedef struct oa_mfcc_options {
  oa_mel_options mel; /* mel stage feeding the DCT */
  int n_mfcc;         /* default 13 if <= 0 */
} oa_mfcc_options;

OA_API void oa_mfcc_options_default(oa_mfcc_options* opt);

/**
 * MFCC: mel spectrogram -> log -> DCT, first n_mfcc coefficients per
 * frame (returned as an oa_spectrogram with n_bins == n_mfcc).
 * out must be zero-initialized; free with oa_spectrogram_free().
 */
OA_API oa_status oa_mfcc(const oa_audio* audio, const oa_mfcc_options* opt, oa_spectrogram* out);

/* --- Spectral descriptors (per frame, over an oa_spectrogram) --- */

/** Per-frame centroid in Hz; *out (n_frames floats) freed with oa_free. */
OA_API oa_status oa_spectral_centroid(const oa_spectrogram* spec, float** out, int* out_count);
/** Per-frame bandwidth in Hz (pinned at the centroid). */
OA_API oa_status oa_spectral_bandwidth(const oa_spectrogram* spec, float** out, int* out_count);
/** Per-frame rolloff frequency at `percent` (0..1] of the energy. */
OA_API oa_status oa_spectral_rolloff(const oa_spectrogram* spec, float percent, float** out,
                                     int* out_count);
/** Per-frame geometric/arithmetic mean ratio (0..1). */
OA_API oa_status oa_spectral_flatness(const oa_spectrogram* spec, float** out, int* out_count);
/** Per-frame positive spectral flux (half-wave rectified, first frame 0). */
OA_API oa_status oa_spectral_flux(const oa_spectrogram* spec, float** out, int* out_count);

/* --- ASR frontend helpers --- */

/** First differences along time, ±width frames; out zero-initialized. */
OA_API oa_status oa_delta(const oa_spectrogram* feats, int width, oa_spectrogram* out);

/** Linear triangular filterbank over the bins; fmin/fmax in Hz, 0 => sr/2. */
OA_API oa_status oa_fbank_from_spectrogram(const oa_spectrogram* spec, int n_filters, float fmin,
                                           float fmax, oa_spectrogram* out);

/** 10*log10(max(v, amin)) referenced to the map max, clamped to top_db below it. */
OA_API oa_status oa_power_to_db(const oa_spectrogram* spec, float amin, float top_db,
                                oa_spectrogram* out);

/** 10^(db/10). */
OA_API oa_status oa_db_to_power(const oa_spectrogram* spec, oa_spectrogram* out);

/** Per-bin mean/variance normalization over time (variance off when 0). */
OA_API oa_status oa_cmvn(const oa_spectrogram* feats, int variance_normalize, oa_spectrogram* out);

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
