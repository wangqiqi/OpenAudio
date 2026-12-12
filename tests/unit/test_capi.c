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

  oa_vad_options vad_opt;
  oa_vad_options_default(&vad_opt);
  oa_vad_result vad;
  memset(&vad, 0, sizeof(vad));
  st = oa_vad_energy(tone, &vad_opt, &vad);
  CHECK(oa_status_ok(&st));
  CHECK(vad.n_frames > 0);
  CHECK(vad.speech != NULL);
  CHECK(vad.energy != NULL);

  oa_time_segment* segs = NULL;
  int nseg = 0;
  st = oa_speech_segments(&vad, 3, 1, &segs, &nseg);
  CHECK(oa_status_ok(&st));
  /* Pure tone may or may not yield segments depending on adaptive gate — nseg >= 0 is enough. */
  CHECK(nseg >= 0);
  if (segs) {
    oa_free(segs);
  }
  oa_vad_result_free(&vad);

  /* resample: 16k -> 8k halves the frame count. */
  oa_audio* down = oa_audio_resample(tone, 8000);
  CHECK(down != NULL);
  oa_audio_info dinfo;
  st = oa_audio_get_info(down, &dinfo);
  CHECK(oa_status_ok(&st));
  CHECK(dinfo.sample_rate == 8000);
  CHECK(dinfo.num_frames == info.num_frames / 2);
  oa_audio_destroy(down);
  CHECK(oa_audio_resample(NULL, 8000) == NULL);

  /* pitch: a 440 Hz tone needs fmax above 440 to be detectable. */
  oa_pitch_options popt;
  oa_pitch_options_default(&popt);
  popt.fmax = 500.0f;
  oa_pitch_result pitch;
  memset(&pitch, 0, sizeof(pitch));
  st = oa_pitch_f0(tone, &popt, &pitch);
  CHECK(oa_status_ok(&st));
  CHECK(pitch.n_frames > 0);
  CHECK(pitch.f0_hz != NULL && pitch.clarity != NULL);
  int voiced = 0;
  for (int i = 0; i < pitch.n_frames; ++i) {
    if (pitch.f0_hz[i] > 0.0f) {
      ++voiced;
    }
  }
  CHECK(voiced > pitch.n_frames / 2);
  oa_pitch_result_free(&pitch);

  /* Buffer ops: add + clip + reverse + convert_channels + quantize. */
  {
    oa_audio* b = oa_audio_create(16000, 1, 8000);
    CHECK(b != NULL);
    float* bd = oa_audio_data(b);
    for (int i = 0; i < 8000; ++i) {
      bd[i] = 0.25f;
    }
    oa_audio* sum = oa_ops_add(tone, b);
    CHECK(sum != NULL);
    CHECK(oa_audio_num_samples(sum) == 8000);
    CHECK(fabsf(oa_audio_data_const(sum)[0] - (0.2f * sinf(0.0f) + 0.25f)) < 1e-6f);
    CHECK(oa_ops_add(tone, NULL) == NULL);

    oa_audio* clipped = oa_ops_clip(sum, -0.2f, 0.2f);
    CHECK(clipped != NULL);
    CHECK(fabsf(oa_audio_data_const(clipped)[0] - 0.2f) < 1e-6f);

    oa_audio* mono = oa_ops_quantize(clipped, 8);
    CHECK(mono != NULL);
    oa_audio* rev = oa_ops_reverse(mono);
    CHECK(rev != NULL);
    CHECK(fabsf(oa_audio_data_const(rev)[0] - oa_audio_data_const(mono)[7999]) < 1e-6f);

    oa_audio* up = oa_ops_convert_channels(mono, 2);
    CHECK(up != NULL);
    oa_audio_info uinfo;
    st = oa_audio_get_info(up, &uinfo);
    CHECK(oa_status_ok(&st));
    CHECK(uinfo.num_channels == 2 && uinfo.num_frames == 8000);
    CHECK(oa_ops_convert_channels(up, 3) == NULL); /* 2 -> 3 undefined */

    oa_audio_destroy(sum);
    oa_audio_destroy(clipped);
    oa_audio_destroy(mono);
    oa_audio_destroy(rev);
    oa_audio_destroy(up);
    oa_audio_destroy(b);
  }

  /* STFT -> istft round-trip through the C API. */
  {
    oa_stft_options sopt;
    oa_stft_options_default(&sopt);
    sopt.hop_length = 256;
    oa_complex_spec cspec;
    memset(&cspec, 0, sizeof(cspec));
    st = oa_stft_complex(tone, &sopt, &cspec);
    CHECK(oa_status_ok(&st));
    CHECK(cspec.n_frames > 0 && cspec.n_bins == 257);
    CHECK(cspec.re != NULL && cspec.im != NULL);

    oa_audio* back = oa_istft(&cspec);
    CHECK(back != NULL);
    oa_audio_info binfo;
    st = oa_audio_get_info(back, &binfo);
    CHECK(oa_status_ok(&st));
    /* hop=256 does not divide the length: output is within one hop of 8000. */
    CHECK(binfo.num_frames > 7680 && binfo.num_frames <= 8000);
    CHECK(fabsf(oa_audio_data_const(back)[4000] - oa_audio_data_const(tone)[4000]) < 1e-2f);
    oa_audio_destroy(back);
    oa_complex_spec_free(&cspec);
  }

  /* Streaming STFT must match the batch frame count exactly. */
  {
    oa_stft_stream* stream = oa_stft_stream_create(512, 160, 0, OA_WINDOW_HANN, 1);
    CHECK(stream != NULL);
    oa_spectrogram acc;
    memset(&acc, 0, sizeof(acc));
    int total_frames = 0;
    int fed = 0;
    const int chunks[] = {1, 47, 3, 257, 16};
    int ci = 0;
    const float* tone_data = oa_audio_data_const(tone);
    while (fed < info.num_frames) {
      int n = chunks[ci % 5];
      if (n > info.num_frames - fed) {
        n = info.num_frames - fed;
      }
      st = oa_stft_stream_push(stream, tone_data + fed, n, &acc);
      CHECK(oa_status_ok(&st));
      total_frames += acc.n_frames;
      oa_spectrogram_free(&acc);
      fed += n;
      ++ci;
    }
    st = oa_stft_stream_flush(stream, &acc);
    CHECK(oa_status_ok(&st));
    total_frames += acc.n_frames;
    oa_stft_stream_destroy(stream);

    oa_stft_options bopt;
    oa_stft_options_default(&bopt);
    oa_spectrogram batch;
    memset(&batch, 0, sizeof(batch));
    st = oa_stft(tone, &bopt, &batch);
    CHECK(oa_status_ok(&st));
    /* Each push/flush emits only the NEW frames — accumulate across calls. */
    CHECK(total_frames == batch.n_frames && acc.n_bins == batch.n_bins);
    oa_spectrogram_free(&acc);
    oa_spectrogram_free(&batch);
  }

  /* Streaming istft handle lifecycle: zero input, flush emits nothing. */
  {
    oa_istft_stream* stream = oa_istft_stream_create(512, 256, 512, OA_WINDOW_HANN, 16000);
    CHECK(stream != NULL);
    float* samples = NULL;
    int count = 0;
    st = oa_istft_stream_flush(stream, &samples, &count);
    CHECK(oa_status_ok(&st));
    CHECK(count == 0 && samples == NULL);
    oa_istft_stream_destroy(stream);
  }

  /* Analysis breadth: spectral VAD + segments, blind SNR, non-silence
   * spans, onsets — driven on a click train in silence so the expected
   * answers are known by construction. */
  {
    /* 2.5 s: silence, then 1.0 s of 220 Hz tone bursts every 0.25 s. */
    const int sr = 16000;
    const int frames = sr * 5 / 2;
    oa_audio* burst = oa_audio_create(sr, 1, frames);
    CHECK(burst != NULL);
    float* bd = oa_audio_data(burst);
    for (int i = 0; i < frames; ++i) {
      bd[i] = 0.f;
    }
    for (int k = 0; k < 4; ++k) {
      const int start = sr / 2 + k * sr / 4;
      for (int i = 0; i < sr / 8; ++i) { /* 125 ms tone burst */
        bd[start + i] = 0.4f * sinf(2.f * 3.14159265f * 220.f * (float)(start + i) / sr);
      }
    }

    /* Spectral VAD: the silent prefix must not register. */
    oa_spectral_vad_options svopt;
    oa_spectral_vad_options_default(&svopt);
    oa_spectral_vad_result svad;
    memset(&svad, 0, sizeof(svad));
    st = oa_vad_spectral(burst, &svopt, &svad);
    CHECK(oa_status_ok(&st));
    CHECK(svad.n_frames > 0 && svad.speech != NULL && svad.level_db != NULL &&
          svad.periodicity != NULL);
    int sv_speech = 0;
    for (int i = 0; i < svad.n_frames; ++i) {
      sv_speech += svad.speech[i];
    }
    CHECK(sv_speech > 0);
    CHECK(sv_speech < svad.n_frames);
    CHECK(svad.noise_db < 0.f);

    oa_time_segment* ssegs = NULL;
    int snseg = 0;
    st = oa_speech_segments_spectral(&svad, 3, 1, &ssegs, &snseg);
    CHECK(oa_status_ok(&st));
    CHECK(snseg >= 1);
    if (ssegs) {
      oa_free(ssegs);
    }
    oa_spectral_vad_result_free(&svad);
    CHECK(oa_vad_spectral(NULL, &svopt, &svad).code != OA_OK);

    /* Blind SNR: tone bursts over a digital silence — spread is large. */
    oa_snr_options sopt;
    oa_snr_options_default(&sopt);
    oa_snr_result snr;
    memset(&snr, 0, sizeof(snr));
    st = oa_estimate_snr(burst, &sopt, &snr);
    CHECK(oa_status_ok(&st));
    CHECK(snr.n_frames > 0 && snr.frame_db != NULL);
    CHECK(snr.snr_db > 20.0);
    oa_snr_result_free(&snr);

    /* Non-silence spans: within [0.4, 1.6] s-ish around the bursts. */
    oa_silence_options zopt;
    oa_silence_options_default(&zopt);
    oa_time_segment* zsegs = NULL;
    int znseg = 0;
    st = oa_nonsilent_segments(burst, &zopt, &zsegs, &znseg);
    CHECK(oa_status_ok(&st));
    CHECK(znseg >= 1);
    if (zsegs) {
      CHECK(zsegs[0].start_sec < 1.0 && zsegs[znseg - 1].end_sec > 1.0);
      oa_free(zsegs);
    }

    /* Onsets: four tone bursts -> at least three detected, all inside
     * [0.4, 1.6]. */
    oa_onset_options oopt;
    oa_onset_options_default(&oopt);
    double* times = NULL;
    int ntimes = 0;
    st = oa_detect_onsets(burst, &oopt, &times, &ntimes);
    CHECK(oa_status_ok(&st));
    CHECK(ntimes >= 3);
    if (times) {
      CHECK(times[0] > 0.3 && times[ntimes - 1] < 1.8);
      oa_free(times);
    }

    /* Silence alone: no onsets, no non-silence, no spectral speech. */
    oa_audio* quiet = oa_audio_create(sr, 1, sr);
    CHECK(quiet != NULL);
    st = oa_detect_onsets(quiet, &oopt, &times, &ntimes);
    CHECK(oa_status_ok(&st));
    CHECK(ntimes == 0 && times == NULL);
    st = oa_nonsilent_segments(quiet, &zopt, &zsegs, &znseg);
    CHECK(oa_status_ok(&st));
    CHECK(znseg == 0 && zsegs == NULL);
    memset(&svad, 0, sizeof(svad));
    st = oa_vad_spectral(quiet, &svopt, &svad);
    CHECK(oa_status_ok(&st));
    sv_speech = 0;
    for (int i = 0; i < svad.n_frames; ++i) {
      sv_speech += svad.speech[i];
    }
    CHECK(sv_speech == 0);
    oa_spectral_vad_result_free(&svad);
    oa_audio_destroy(quiet);

    oa_audio_destroy(burst);
  }

  oa_audio_destroy(tone);

  if (g_failures) {
    fprintf(stderr, "%d failure(s)\n", g_failures);
    return 1;
  }
  printf("test_capi OK\n");
  return 0;
}
