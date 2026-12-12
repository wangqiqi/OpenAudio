#pragma once

/**
 * DSP via C API: magnitude STFT, complex STFT + istft, and the streaming
 * StftStream / IstftStream handles.
 */

#include <oa/capi/oa_audio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* WindowType values match oa::dsp::WindowType. */
enum oa_window_type { OA_WINDOW_HANN = 0, OA_WINDOW_HAMMING = 1, OA_WINDOW_RECTANGULAR = 2 };

typedef struct oa_stft_options {
  int n_fft;       /* default 512 if <= 0 */
  int hop_length;  /* default 160 if <= 0 */
  int win_length;  /* 0 => n_fft */
  int window;      /* oa_window_type */
  int center;      /* nonzero = center padding */
} oa_stft_options;

typedef struct oa_spectrogram {
  float* data; /* row-major [n_frames * n_bins], owned; free with oa_spectrogram_free */
  int n_frames;
  int n_bins;
  int hop_length;
  int n_fft;
  int sample_rate;
} oa_spectrogram;

typedef struct oa_complex_spec {
  float* re; /* row-major [n_frames * n_bins], owned; free with oa_complex_spec_free */
  float* im; /* row-major [n_frames * n_bins], owned; free with oa_complex_spec_free */
  int n_frames;
  int n_bins;
  int hop_length;
  int n_fft;
  int win_length; /* 0 => n_fft */
  int window;     /* oa_window_type */
  int center;
  int sample_rate;
} oa_complex_spec;

typedef struct oa_stft_stream oa_stft_stream;
typedef struct oa_istft_stream oa_istft_stream;

OA_API void oa_stft_options_default(oa_stft_options* opt);

/** Magnitude STFT (mono mixdown). out must be zero-initialized. */
OA_API oa_status oa_stft(const oa_audio* audio, const oa_stft_options* opt, oa_spectrogram* out);
OA_API void oa_spectrogram_free(oa_spectrogram* spec);

/** Complex STFT: keeps phase so oa_istft() can invert it. */
OA_API oa_status oa_stft_complex(const oa_audio* audio, const oa_stft_options* opt,
                                 oa_complex_spec* out);

/** Overlap-add inverse; returns a new owned mono handle (NULL on failure). */
OA_API oa_audio* oa_istft(const oa_complex_spec* spec);

OA_API void oa_complex_spec_free(oa_complex_spec* spec);

/* Streaming STFT (center=false or true framings; matches batch output). */
OA_API oa_stft_stream* oa_stft_stream_create(int n_fft, int hop_length, int win_length,
                                             int window, int center);
/** Append n mono samples; *out receives the newly completed frames. */
OA_API oa_status oa_stft_stream_push(oa_stft_stream* stream, const float* mono, int n,
                                     oa_spectrogram* out);
OA_API oa_status oa_stft_stream_flush(oa_stft_stream* stream, oa_spectrogram* out);
OA_API void oa_stft_stream_destroy(oa_stft_stream* stream);

/* Streaming istft (center=false framings). */
OA_API oa_istft_stream* oa_istft_stream_create(int n_fft, int hop_length, int win_length,
                                               int window, int sample_rate);
/** Push one complex frame (n_bins values each); samples land in *out (oa_free). */
OA_API oa_status oa_istft_stream_push(oa_istft_stream* stream, const float* re, const float* im,
                                      float** out_samples, int* out_count);
OA_API oa_status oa_istft_stream_flush(oa_istft_stream* stream, float** out_samples,
                                       int* out_count);
OA_API void oa_istft_stream_destroy(oa_istft_stream* stream);

#ifdef __cplusplus
} /* extern "C" */
#endif
