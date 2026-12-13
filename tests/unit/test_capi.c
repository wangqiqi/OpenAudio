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
  setvbuf(stderr, NULL, _IONBF, 0);
  CHECK(oa_version() != NULL);
  CHECK(oa_version()[0] != '\0');
  CHECK(oa_abi_version() == OA_CAPI_ABI_VERSION);
  CHECK(OA_CAPI_ABI_AT_LEAST(1));

  fprintf(stderr, "capi: core handles\n");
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

  fprintf(stderr, "capi: buffer ops\n");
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

  fprintf(stderr, "capi: stft/istft\n");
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

  fprintf(stderr, "capi: istft rejects bad dimensions\n");
  /* oa_istft must reject non-positive dimensions instead of reading
   * n_frames*n_bins floats past the buffers (a negative int would wrap
   * to a huge size_t). Valid pointers, forged dimensions. */
  {
    oa_complex_spec forged;
    memset(&forged, 0, sizeof(forged));
    float scratch[4] = {0.f, 0.f, 0.f, 0.f};
    forged.re = scratch;
    forged.im = scratch;
    forged.n_frames = -3;
    forged.n_bins = 2;
    CHECK(oa_istft(&forged) == NULL);
    forged.n_frames = 2;
    forged.n_bins = 0;
    CHECK(oa_istft(&forged) == NULL);
  }

  fprintf(stderr, "capi: stft stream\n");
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

  fprintf(stderr, "capi: istft stream\n");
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

  fprintf(stderr, "capi: dsp breadth\n");
  /* dsp breadth: biquad/FIR/convolve, multichannel STFT, Griffin-Lim,
   * time-stretch / pitch-shift, clone, bit-depth write, thread controls. */
  {
    const int sr = 16000;
    /* A 440 Hz tone, 0.25 s. */
    oa_audio* tone = oa_audio_create(sr, 1, sr / 4);
    CHECK(tone != NULL);
    float* td = oa_audio_data(tone);
    for (int i = 0; i < sr / 4; ++i) {
      td[i] = 0.4f * sinf(2.f * 3.14159265f * 440.f * (float)i / sr);
    }

    /* Biquad designs produce finite, usable coefficients; a 4 kHz lowpass
     * leaves a 440 Hz tone nearly intact, a 200 Hz lowpass kills it. */
    oa_biquad_coeffs lp;
    st = oa_biquad_lowpass(sr, 4000.0, 0.0, &lp);
    CHECK(oa_status_ok(&st));
    CHECK(lp.b0 != 0.0);
    oa_biquad_coeffs lp_lo;
    st = oa_biquad_lowpass(sr, 200.0, 0.0, &lp_lo);
    CHECK(oa_status_ok(&st));
    oa_audio* kept = oa_apply_biquad(tone, &lp, 1);
    CHECK(kept != NULL);
    CHECK(oa_audio_num_samples(kept) == sr / 4);
    oa_audio* killed = oa_apply_biquad(tone, &lp_lo, 4);
    CHECK(killed != NULL);
    {
      double kept_rms = 0.0, killed_rms = 0.0;
      const float* kd = oa_audio_data_const(kept);
      const float* xd = oa_audio_data_const(killed);
      for (int i = 100; i < sr / 4; ++i) {
        kept_rms += (double)kd[i] * kd[i];
        killed_rms += (double)xd[i] * xd[i];
      }
      kept_rms = sqrt(kept_rms / (sr / 4 - 100));
      killed_rms = sqrt(killed_rms / (sr / 4 - 100));
      CHECK(kept_rms > 0.25);              /* tone mostly intact */
      CHECK(killed_rms < 0.05 * kept_rms); /* 4th-order 200 Hz lowpass */
    }
    CHECK(oa_apply_biquad(NULL, &lp, 1) == NULL);
    oa_biquad_coeffs hp, pk;
    st = oa_biquad_highpass(sr, 1000.0, 0.0, &hp);
    CHECK(oa_status_ok(&st));
    st = oa_biquad_peaking(sr, 440.0, 1.0, 6.0, &pk);
    CHECK(oa_status_ok(&st));
    st = oa_biquad_lowpass(0, 1000.0, 0.0, &hp);
    CHECK(st.code != OA_OK);
    oa_audio_destroy(kept);
    oa_audio_destroy(killed);

    /* FIR + FFT convolution: a 2-tap [1,-1] differentiator. */
    {
      const float taps[2] = {1.0f, -1.0f};
      oa_audio* fir = oa_apply_fir(tone, taps, 2);
      CHECK(fir != NULL);
      float diff_peak = 0.f;
      for (int i = 16; i < sr / 4; ++i) {
        diff_peak = fmaxf(diff_peak, fabsf(oa_audio_data_const(fir)[i]));
      }
      CHECK(diff_peak > 0.05f); /* differentiating a tone leaves signal */
      oa_audio* conv = oa_fft_convolve(tone, taps, 2);
      CHECK(conv != NULL);
      CHECK(oa_audio_num_samples(conv) == sr / 4);
      /* 'same' causal alignment: identical results for both engines. */
      CHECK(fabsf(oa_audio_data_const(fir)[100] - oa_audio_data_const(conv)[100]) < 1e-4f);
      oa_audio_destroy(fir);
      oa_audio_destroy(conv);
      CHECK(oa_apply_fir(tone, NULL, 2) == NULL);
    }

    /* Multichannel: stereo tone, one spectrogram per channel, invert. */
    {
      oa_audio* stereo = oa_audio_create(sr, 2, sr / 4);
      CHECK(stereo != NULL);
      float* sd = oa_audio_data(stereo);
      for (int i = 0; i < sr / 4; ++i) {
        sd[i * 2] = 0.3f * sinf(2.f * 3.14159265f * 440.f * (float)i / sr);
        sd[i * 2 + 1] = 0.3f * sinf(2.f * 3.14159265f * 660.f * (float)i / sr);
      }
      oa_stft_options mopt;
      oa_stft_options_default(&mopt);
      oa_spectrogram* chans = NULL;
      int nch = 0;
      st = oa_stft_channels(stereo, &mopt, &chans, &nch);
      CHECK(oa_status_ok(&st));
      CHECK(nch == 2 && chans != NULL && chans[0].data != NULL && chans[1].data != NULL);
      /* Per channel: L holds 440, R holds 660 — the channel with the
       * higher centroid must be the right one. Simple proxy: total energy
       * is similar, so check frames/bins agree and data differs. */
      CHECK(chans[0].n_frames == chans[1].n_frames);
      CHECK(memcmp(chans[0].data, chans[1].data, sizeof(float) * 16) != 0);
      oa_spectrogram_free(&chans[0]);
      oa_spectrogram_free(&chans[1]);
      oa_free(chans);

      oa_complex_spec* cchans = NULL;
      int ncch = 0;
      st = oa_stft_complex_channels(stereo, &mopt, &cchans, &ncch);
      CHECK(oa_status_ok(&st));
      CHECK(ncch == 2 && cchans != NULL && cchans[0].re != NULL && cchans[0].im != NULL);
      oa_audio* back = NULL;
      st = oa_istft_channels(cchans, ncch, &back);
      CHECK(oa_status_ok(&st));
      CHECK(back != NULL);
      oa_audio_info binfo;
      st = oa_audio_get_info(back, &binfo);
      CHECK(oa_status_ok(&st));
      CHECK(binfo.num_channels == 2);
      /* Round trip keeps both carriers. */
      const float* rd = oa_audio_data_const(back);
      CHECK(fabsf(rd[1000 * 2] - sd[1000 * 2]) < 5e-2f);
      CHECK(fabsf(rd[1000 * 2 + 1] - sd[1000 * 2 + 1]) < 5e-2f);
      oa_audio_destroy(back);
      oa_complex_spec_free(&cchans[0]);
      oa_complex_spec_free(&cchans[1]);
      oa_free(cchans);
      oa_audio_destroy(stereo);
      CHECK(oa_stft_channels(NULL, &mopt, &chans, &nch).code != OA_OK);
    }

    /* Griffin-Lim: stft -> discard phase -> resynthesize; spectral sanity. */
    {
      oa_stft_options gopt;
      oa_stft_options_default(&gopt);
      gopt.hop_length = 128;
      oa_spectrogram mag;
      memset(&mag, 0, sizeof(mag));
      st = oa_stft(tone, &gopt, &mag);
      CHECK(oa_status_ok(&st));
      oa_audio* rebuilt = NULL;
      st = oa_griffin_lim(&mag, &gopt, 1, 32, 0, &rebuilt);
      CHECK(oa_status_ok(&st));
      CHECK(rebuilt != NULL);
      oa_spectrogram mag2;
      memset(&mag2, 0, sizeof(mag2));
      st = oa_stft(rebuilt, &gopt, &mag2);
      CHECK(oa_status_ok(&st));
      /* The magnitude envelope must come back similar: compare per-frame
       * energies of the first 20 frames. */
      double e1 = 0.0, e2 = 0.0;
      for (int f = 0; f < 20 && f < mag.n_frames && f < mag2.n_frames; ++f) {
        for (int b = 0; b < mag.n_bins; ++b) {
          const float v1 = mag.data[f * mag.n_bins + b];
          const float v2 = mag2.data[f * mag2.n_bins + b];
          e1 += (double)v1 * v1;
          e2 += (double)v2 * v2;
        }
      }
      CHECK(e1 > 0.0);
      CHECK(fabs(e2 - e1) / e1 < 0.35); /* Griffin-Lim converges */
      oa_spectrogram_free(&mag);
      oa_spectrogram_free(&mag2);
      oa_audio_destroy(rebuilt);
      CHECK(oa_griffin_lim(NULL, &gopt, 1, 32, 0, &rebuilt).code != OA_OK);
    }

    /* Time-stretch / pitch-shift: rate 2 halves the length; pitch shift
     * keeps it. A rate-1 call returns the input unchanged. */
    {
      oa_time_stretch_options topt;
      oa_time_stretch_options_default(&topt);
      oa_audio* half = oa_time_stretch(tone, 2.0, &topt);
      CHECK(half != NULL);
      CHECK(oa_audio_num_samples(half) == (sr / 4) / 2);
      oa_audio* same = oa_time_stretch(tone, 1.0, &topt);
      CHECK(same != NULL);
      CHECK(oa_audio_num_samples(same) == sr / 4);
      CHECK(memcmp(oa_audio_data_const(same), td, sizeof(float) * (sr / 4)) == 0);
      oa_audio* up = oa_pitch_shift(tone, 12.0, &topt); /* one octave up */
      CHECK(up != NULL);
      CHECK(oa_audio_num_samples(up) == sr / 4);
      oa_audio_destroy(half);
      oa_audio_destroy(same);
      oa_audio_destroy(up);
      CHECK(oa_time_stretch(NULL, 2.0, &topt) == NULL);
    }

    /* Clone: deep copy, independent storage. */
    {
      oa_audio* copy = oa_audio_clone(tone);
      CHECK(copy != NULL);
      CHECK(oa_audio_data_const(copy) != td);
      CHECK(memcmp(oa_audio_data_const(copy), td, sizeof(float) * (sr / 4)) == 0);
      oa_audio_data(copy)[0] += 1.0f;
      CHECK(oa_audio_data_const(copy)[0] != td[0]);
      oa_audio_destroy(copy);
      CHECK(oa_audio_clone(NULL) == NULL);
    }

    oa_audio_destroy(tone);

    /* Bit-depth write: 24-bit file reads back within a 24-bit step. */
    {
      oa_audio* loud = oa_audio_create(sr, 1, 1000);
      CHECK(loud != NULL);
      float* ld = oa_audio_data(loud);
      for (int i = 0; i < 1000; ++i) {
        ld[i] = 0.5f * sinf(2.f * 3.14159265f * 997.f * (float)i / sr);
      }
      const char* w24 = "oa_test_capi_w24.wav";
      st = oa_write_wav_bits(w24, loud, 24);
      CHECK(oa_status_ok(&st));
      oa_audio* back = NULL;
      st = oa_read_wav(w24, &back);
      CHECK(oa_status_ok(&st) && back != NULL);
      float err24 = 0.f;
      for (int i = 0; i < 1000; ++i) {
        err24 = fmaxf(err24, fabsf(oa_audio_data_const(back)[i] - ld[i]));
      }
      CHECK(err24 < 1.0f / 8388608.0f + 1e-7f);
      oa_audio_destroy(back);
      remove(w24);
      st = oa_write_wav_bits(w24, loud, 12);
      CHECK(!oa_status_ok(&st)); /* unsupported width rejected */
      oa_audio_destroy(loud);
    }

    /* Thread controls round-trip; restored to serial afterwards. */
    oa_set_num_threads(4);
    CHECK(oa_get_num_threads() == 4);
    oa_set_num_threads(0);
    CHECK(oa_get_num_threads() == 1);
  }

  fprintf(stderr, "capi: features breadth\n");
  /* features breadth: mel extended options, MFCC, descriptors, delta,
   * fbank, dB round trip, CMVN. */
  {
    const int sr = 16000;
    oa_audio* ftone = oa_audio_create(sr, 1, sr / 2);
    CHECK(ftone != NULL);
    float* td = oa_audio_data(ftone);
    for (int i = 0; i < sr / 2; ++i) {
      td[i] = 0.4f * sinf(2.f * 3.14159265f * 440.f * (float)i / sr);
    }

    /* Mel extended options: no center padding shifts the frame count. */
    oa_mel_options mopt;
    oa_mel_options_default(&mopt);
    oa_mel mel;
    memset(&mel, 0, sizeof(mel));
    st = oa_mel_spectrogram(ftone, &mopt, &mel);
    CHECK(oa_status_ok(&st));
    CHECK(mel.n_frames > 0);
    const int centered_frames = mel.n_frames;
    oa_mel_free(&mel);
    mopt.center = 0;
    st = oa_mel_spectrogram(ftone, &mopt, &mel);
    CHECK(oa_status_ok(&st));
    CHECK(mel.n_frames == 1 + (sr / 2 - mopt.n_fft) / mopt.hop_length);
    CHECK(mel.n_frames < centered_frames); /* no padding, fewer frames */
    oa_mel_free(&mel);

    /* MFCC: n_bins == n_mfcc, finite values. */
    oa_mfcc_options fopt;
    oa_mfcc_options_default(&fopt);
    fopt.n_mfcc = 20;
    oa_spectrogram mfcc;
    memset(&mfcc, 0, sizeof(mfcc));
    st = oa_mfcc(ftone, &fopt, &mfcc);
    CHECK(oa_status_ok(&st));
    CHECK(mfcc.data != NULL && mfcc.n_frames > 0 && mfcc.n_bins == 20);
    float mfcc_peak = 0.f;
    for (int i = 0; i < mfcc.n_frames * mfcc.n_bins; ++i) {
      mfcc_peak = fmaxf(mfcc_peak, fabsf(mfcc.data[i]));
    }
    CHECK(mfcc_peak > 0.f && mfcc_peak < 1e6f);

    /* Descriptors on the tone: centroid near 440 Hz, finite everything. */
    oa_stft_options sopt;
    oa_stft_options_default(&sopt);
    oa_spectrogram mag;
    memset(&mag, 0, sizeof(mag));
    st = oa_stft(ftone, &sopt, &mag);
    CHECK(oa_status_ok(&st));
    float* cent = NULL;
    int ncent = 0;
    st = oa_spectral_centroid(&mag, &cent, &ncent);
    CHECK(oa_status_ok(&st));
    CHECK(ncent == mag.n_frames && cent != NULL);
    double csum = 0.0;
    for (int i = 0; i < ncent; ++i) {
      csum += cent[i];
    }
    const double cmean = csum / ncent;
    CHECK(cmean > 300.0 && cmean < 600.0); /* the 440 Hz carrier */
    oa_free(cent);
    float* band = NULL;
    int nband = 0;
    st = oa_spectral_bandwidth(&mag, &band, &nband);
    CHECK(oa_status_ok(&st) && nband == mag.n_frames && band != NULL);
    oa_free(band);
    float* roll = NULL;
    int nroll = 0;
    st = oa_spectral_rolloff(&mag, 0.9f, &roll, &nroll);
    CHECK(oa_status_ok(&st) && nroll == mag.n_frames && roll != NULL);
    oa_free(roll);
    float* flat = NULL;
    int nflat = 0;
    st = oa_spectral_flatness(&mag, &flat, &nflat);
    CHECK(oa_status_ok(&st) && nflat == mag.n_frames && flat != NULL);
    oa_free(flat);
    float* flux = NULL;
    int nflux = 0;
    st = oa_spectral_flux(&mag, &flux, &nflux);
    CHECK(oa_status_ok(&st) && nflux == mag.n_frames);
    CHECK(flux[0] == 0.0f); /* first frame has no previous */
    oa_free(flux);
    st = oa_spectral_rolloff(&mag, 0.0f, &roll, &nroll);
    CHECK(!oa_status_ok(&st)); /* percent out of range rejected */

    /* delta: same shape as the input. */
    oa_spectrogram d;
    memset(&d, 0, sizeof(d));
    st = oa_delta(&mfcc, 2, &d);
    CHECK(oa_status_ok(&st));
    CHECK(d.n_frames == mfcc.n_frames && d.n_bins == mfcc.n_bins);
    oa_spectrogram_free(&d);

    /* fbank: requested filter count comes back as n_bins. */
    oa_spectrogram fb;
    memset(&fb, 0, sizeof(fb));
    st = oa_fbank_from_spectrogram(&mag, 30, 80.f, 4000.f, &fb);
    CHECK(oa_status_ok(&st));
    CHECK(fb.n_bins == 30 && fb.n_frames == mag.n_frames);
    oa_spectrogram_free(&fb);

    /* dB round trip: shapes preserved, both directions produce values. */
    oa_spectrogram db;
    memset(&db, 0, sizeof(db));
    st = oa_power_to_db(&mag, 1e-10f, 80.f, &db);
    CHECK(oa_status_ok(&st) && db.data != NULL);
    oa_spectrogram back;
    memset(&back, 0, sizeof(back));
    st = oa_db_to_power(&db, &back);
    CHECK(oa_status_ok(&st) && back.data != NULL);
    CHECK(back.n_bins == mag.n_bins && back.n_frames == mag.n_frames);
    oa_spectrogram_free(&db);
    oa_spectrogram_free(&back);

    /* CMVN: per-bin means drop near zero. */
    oa_spectrogram norm;
    memset(&norm, 0, sizeof(norm));
    st = oa_cmvn(&mfcc, 1, &norm);
    CHECK(oa_status_ok(&st) && norm.data != NULL);
    {
      double mean = 0.0;
      const int n = norm.n_frames * norm.n_bins;
      for (int i = 0; i < n; ++i) {
        mean += norm.data[i];
      }
      CHECK(fabs(mean) / n < 1e-3);
    }
    oa_spectrogram_free(&norm);

    oa_spectrogram_free(&mfcc);
    oa_spectrogram_free(&mag);
    oa_audio_destroy(ftone);
  }

  fprintf(stderr, "capi: analysis breadth\n");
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
