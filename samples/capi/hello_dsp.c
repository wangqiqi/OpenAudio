/* New-surface C API tour: buffer ops, complex STFT -> istft round-trip and
 * the streaming STFT handle. Free every owned handle; NULL = failure. */

#include <oa/capi/oa.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static oa_audio* expect_audio(oa_audio* p, const char* what) {
  if (!p) {
    fprintf(stderr, "%s failed\n", what);
    exit(1);
  }
  return p;
}

static void expect_status(oa_status st, const char* what) {
  if (!oa_status_ok(&st)) {
    fprintf(stderr, "%s failed: %s\n", what, st.message);
    exit(1);
  }
}

int main(void) {
  oa_audio* tone = oa_audio_create(16000, 1, 8000);
  expect_audio(tone, "oa_audio_create");
  float* td = oa_audio_data(tone);
  for (int i = 0; i < 8000; ++i) {
    td[i] = 0.3f * sinf(2.0f * 3.14159265f * 440.0f * (float)i / 16000.0f);
  }

  /* Buffer ops: weighted mix + peak normalization. */
  oa_audio* hum = oa_audio_create(16000, 1, 8000);
  float* hd = oa_audio_data(hum);
  for (int i = 0; i < 8000; ++i) {
    hd[i] = 0.1f * sinf(2.0f * 3.14159265f * 60.0f * (float)i / 16000.0f);
  }
  oa_audio* mixed = expect_audio(oa_ops_mix_weighted(tone, 0.8f, hum, 0.2f), "oa_ops_mix_weighted");
  oa_audio* loud = expect_audio(oa_ops_normalize_peak(mixed, 0.9f), "oa_ops_normalize_peak");
  printf("ops: mixed + normalized %d samples\n", oa_audio_num_samples(loud));

  /* Complex STFT -> istft round-trip. */
  oa_stft_options sopt;
  oa_stft_options_default(&sopt);
  sopt.hop_length = 256;
  oa_complex_spec spec;
  memset(&spec, 0, sizeof(spec));
  expect_status(oa_stft_complex(tone, &sopt, &spec), "oa_stft_complex");
  oa_audio* back = expect_audio(oa_istft(&spec), "oa_istft");
  printf("stft(%d frames) -> istft(%d frames), mid err = %.2e\n", spec.n_frames,
         oa_audio_num_samples(back),
         fabsf(oa_audio_data_const(back)[4000] - td[4000]));
  oa_complex_spec_free(&spec);
  oa_audio_destroy(back);

  /* Streaming STFT: chunked pushes accumulate to the batch frame count. */
  oa_stft_stream* stream = oa_stft_stream_create(512, 256, 0, OA_WINDOW_HANN, 1);
  if (!stream) {
    fprintf(stderr, "oa_stft_stream_create failed\n");
    return 1;
  }
  oa_spectrogram acc;
  memset(&acc, 0, sizeof(acc));
  int total = 0;
  int fed = 0;
  int ci = 0;
  const int chunks[] = {1, 137, 3, 251, 64};
  while (fed < 8000) {
    int n = chunks[ci % 5];
    if (n > 8000 - fed) {
      n = 8000 - fed;
    }
    expect_status(oa_stft_stream_push(stream, td + fed, n, &acc), "push");
    total += acc.n_frames;
    oa_spectrogram_free(&acc);
    fed += n;
    ++ci;
  }
  expect_status(oa_stft_stream_flush(stream, &acc), "flush");
  total += acc.n_frames;
  oa_spectrogram_free(&acc);

  oa_spectrogram batch;
  memset(&batch, 0, sizeof(batch));
  expect_status(oa_stft(tone, &sopt, &batch), "oa_stft");
  printf("streaming stft frames=%d (batch=%d)\n", total, batch.n_frames);
  oa_spectrogram_free(&batch);
  oa_stft_stream_destroy(stream);

  oa_audio_destroy(mixed);
  oa_audio_destroy(loud);
  oa_audio_destroy(hum);
  oa_audio_destroy(tone);
  return 0;
}
