#include <oa/capi/oa.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond)                                                                          \
  do {                                                                                       \
    if (!(cond)) {                                                                           \
      fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);                         \
      ++g_failures;                                                                          \
    }                                                                                        \
  } while (0)

int main(void) {
  CHECK(oa_version() != NULL);
  CHECK(oa_version()[0] != '\0');

  oa_audio* tone = oa_audio_create(16000, 1, 8000);
  CHECK(tone != NULL);
  oa_audio_info info;
  oa_status st = oa_audio_get_info(tone, &info);
  CHECK(oa_status_ok(&st));
  CHECK(info.sample_rate == 16000);
  CHECK(info.num_channels == 1);
  CHECK(info.num_frames == 8000);

  float* data = oa_audio_data(tone);
  CHECK(data != NULL);
  for (int i = 0; i < info.num_frames; ++i) {
    data[i] = 0.2f * sinf(2.f * 3.14159265f * 440.f * (float)i / 16000.f);
  }

  const char* wav = "oa_test_capi_roundtrip.wav";
  st = oa_write_wav(wav, tone);
  CHECK(oa_status_ok(&st));

  oa_audio* loaded = NULL;
  st = oa_read_wav(wav, &loaded);
  CHECK(oa_status_ok(&st));
  CHECK(loaded != NULL);
  oa_audio_destroy(loaded);
  remove(wav);

  oa_mel_options mel_opt;
  oa_mel_options_default(&mel_opt);
  oa_mel mel;
  memset(&mel, 0, sizeof(mel));
  st = oa_mel_spectrogram(tone, &mel_opt, &mel);
  CHECK(oa_status_ok(&st));
  CHECK(mel.data != NULL);
  CHECK(mel.n_mels == 80);
  CHECK(mel.n_frames > 0);
  oa_mel_free(&mel);

  oa_audio_destroy(tone);

  if (g_failures) {
    fprintf(stderr, "%d failure(s)\n", g_failures);
    return 1;
  }
  printf("test_capi OK\n");
  return 0;
}
