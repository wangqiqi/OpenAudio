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
/* Both members and the dimensions must come from this library
 * (oa_stft_complex / oa_stft_complex_channels): oa_istft() trusts
 * n_frames/n_bins to describe the re/im buffers and rejects only
 * non-positive dimensions. Hand-filled specs are not supported. */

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

/* --- Filters (RBJ biquads, FIR, FFT convolution; per channel, length kept) --- */

typedef struct oa_biquad_coeffs {
  double b0, b1, b2, a1, a2; /* a0 == 1: y = b0*x + b1*x1 + b2*x2 - a1*y1 - a2*y2 */
} oa_biquad_coeffs;

OA_API oa_status oa_biquad_lowpass(int sample_rate, double cutoff_hz, double q, oa_biquad_coeffs* out);
OA_API oa_status oa_biquad_highpass(int sample_rate, double cutoff_hz, double q, oa_biquad_coeffs* out);
OA_API oa_status oa_biquad_bandpass(int sample_rate, double center_hz, double q, oa_biquad_coeffs* out);
OA_API oa_status oa_biquad_notch(int sample_rate, double center_hz, double q, oa_biquad_coeffs* out);
OA_API oa_status oa_biquad_peaking(int sample_rate, double center_hz, double q, double gain_db,
                                   oa_biquad_coeffs* out);
OA_API oa_status oa_biquad_lowshelf(int sample_rate, double cutoff_hz, double gain_db,
                                    oa_biquad_coeffs* out);
OA_API oa_status oa_biquad_highshelf(int sample_rate, double cutoff_hz, double gain_db,
                                     oa_biquad_coeffs* out);

/** q <= 0 uses the design's default (0.707). Result: new owned handle (NULL on failure). */
OA_API oa_audio* oa_apply_biquad(const oa_audio* audio, const oa_biquad_coeffs* coeffs, int stages);
OA_API oa_audio* oa_apply_fir(const oa_audio* audio, const float* taps, int n_taps);
OA_API oa_audio* oa_fft_convolve(const oa_audio* audio, const float* kernel, int n_kernel);

/* --- Multichannel STFT (no downmix; one spectrogram per input channel) --- */

/**
 * *out is a heap array of `*out_count` spectrograms: free each entry with
 * oa_spectrogram_free() / oa_complex_spec_free(), then the array with oa_free().
 */
OA_API oa_status oa_stft_channels(const oa_audio* audio, const oa_stft_options* opt,
                                  oa_spectrogram** out, int* out_count);
OA_API oa_status oa_stft_complex_channels(const oa_audio* audio, const oa_stft_options* opt,
                                          oa_complex_spec** out, int* out_count);
/** Inverse: one output channel per spectrogram, in order; new owned handle. */
OA_API oa_status oa_istft_channels(const oa_complex_spec* channels, int count, oa_audio** out);

/* --- Griffin-Lim resynthesis --- */

/**
 * Estimate a signal whose magnitude STFT matches `mag` (as oa_stft produces;
 * n_bins must equal n_fft/2+1). num_channels <= 0 means mono. iterations
 * <= 0 uses the default (32); seed != 0 starts from reproducible random
 * phases. *out: new owned handle.
 */
OA_API oa_status oa_griffin_lim(const oa_spectrogram* mag, const oa_stft_options* opt,
                                int num_channels, int iterations, unsigned seed, oa_audio** out);

/* --- Time-scale modification (WSOLA) --- */

typedef struct oa_time_stretch_options {
  int frame_length; /* 0 => 32 ms rounded to a power of two */
  int hop_length;   /* 0 => frame_length / 2 */
  int tolerance;    /* 0 => frame_length / 2 */
} oa_time_stretch_options;

OA_API void oa_time_stretch_options_default(oa_time_stretch_options* opt);

/** Stretch by `rate` (2 = half duration, 0.5 = double; range [1/8, 8]);
 * pitch, timbre and sample rate unchanged. New owned handle. */
OA_API oa_audio* oa_time_stretch(const oa_audio* audio, double rate,
                                 const oa_time_stretch_options* opt);

/** Shift pitch by `semitones`, duration kept (formants move with it). */
OA_API oa_audio* oa_pitch_shift(const oa_audio* audio, double semitones,
                                const oa_time_stretch_options* opt);

#ifdef __cplusplus
} /* extern "C" */
#endif
