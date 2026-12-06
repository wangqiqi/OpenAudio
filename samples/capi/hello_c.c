#include <oa/capi/oa.h>

#include <stdio.h>

int main(int argc, char** argv) {
  printf("OpenAudio C API %s\n", oa_version());

  const char* path = argc > 1 ? argv[1] : "samples/testdata/speech/sample-speech-short.wav";
  oa_audio* audio = NULL;
  oa_status st = oa_read_wav(path, &audio);
  if (!oa_status_ok(&st)) {
    fprintf(stderr, "oa_read_wav failed: %s\n", st.message);
    return 1;
  }

  oa_audio_info info;
  oa_audio_get_info(audio, &info);
  printf("wav: %d Hz, %d ch, %d frames\n", info.sample_rate, info.num_channels, info.num_frames);

  oa_mel_options opt;
  oa_mel_options_default(&opt);
  oa_mel mel = {0};
  st = oa_mel_spectrogram(audio, &opt, &mel);
  if (!oa_status_ok(&st)) {
    fprintf(stderr, "oa_mel_spectrogram failed: %s\n", st.message);
    oa_audio_destroy(audio);
    return 1;
  }
  printf("mel: frames=%d mels=%d\n", mel.n_frames, mel.n_mels);
  oa_mel_free(&mel);

  oa_vad_options vopt;
  oa_vad_options_default(&vopt);
  oa_vad_result vad = {0};
  st = oa_vad_energy(audio, &vopt, &vad);
  if (!oa_status_ok(&st)) {
    fprintf(stderr, "oa_vad_energy failed: %s\n", st.message);
    oa_audio_destroy(audio);
    return 1;
  }
  oa_time_segment* segs = NULL;
  int nseg = 0;
  st = oa_speech_segments(&vad, 3, 1, &segs, &nseg);
  if (!oa_status_ok(&st)) {
    fprintf(stderr, "oa_speech_segments failed: %s\n", st.message);
    oa_vad_result_free(&vad);
    oa_audio_destroy(audio);
    return 1;
  }
  printf("vad: frames=%d segments=%d\n", vad.n_frames, nseg);
  if (nseg > 0 && segs) {
    printf("  first segment: %.2f .. %.2f s\n", segs[0].start_sec, segs[0].end_sec);
  }
  oa_free(segs);
  oa_vad_result_free(&vad);
  oa_audio_destroy(audio);
  return 0;
}
