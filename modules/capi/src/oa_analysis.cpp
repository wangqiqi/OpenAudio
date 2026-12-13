#include <oa/capi/oa_analysis.h>

#include "capi_internal.hpp"

#include <oa/analysis/analysis.hpp>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" {

void oa_pitch_options_default(oa_pitch_options* opt) {
  if (!opt) {
    return;
  }
  opt->frame_length = 640;
  opt->hop_length = 160;
  opt->fmin = 80.f;
  opt->fmax = 400.f;
  opt->clarity_threshold = 0.35f;
}

oa_status oa_pitch_f0(const oa_audio* audio, const oa_pitch_options* opt, oa_pitch_result* out) {
  if (!audio || !out) {
    return oa::capi::invalid_arg("oa_pitch_f0: null");
  }
  std::memset(out, 0, sizeof(*out));

  oa::analysis::PitchOptions popt;
  if (opt) {
    if (opt->frame_length > 0) {
      popt.frame_length = opt->frame_length;
    }
    if (opt->hop_length > 0) {
      popt.hop_length = opt->hop_length;
    }
    if (opt->fmin > 0.f) {
      popt.fmin = opt->fmin;
    }
    if (opt->fmax > popt.fmin) {
      popt.fmax = opt->fmax;
    }
    if (opt->clarity_threshold > 0.f) {
      popt.clarity_threshold = opt->clarity_threshold;
    }
  }

  OA_CAPI_TRY_STAT({
    auto pitch = oa::analysis::pitchF0(audio->buffer, popt);
    if (!pitch) {
      return oa::capi::from_status(pitch.status());
    }

    const int n = static_cast<int>(pitch->f0_hz.size());
    auto* f0 = static_cast<float*>(std::malloc(static_cast<std::size_t>(n) * sizeof(float)));
    auto* clarity = static_cast<float*>(std::malloc(static_cast<std::size_t>(n) * sizeof(float)));
    if (!f0 || !clarity) {
      std::free(f0);
      std::free(clarity);
      return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
    }
    for (int i = 0; i < n; ++i) {
      f0[i] = pitch->f0_hz[static_cast<std::size_t>(i)];
      clarity[i] = pitch->clarity[static_cast<std::size_t>(i)];
    }
    out->f0_hz = f0;
    out->clarity = clarity;
    out->n_frames = n;
    out->hop_length = pitch->hop_length;
    out->frame_length = pitch->frame_length;
    out->sample_rate = pitch->sample_rate;
    return oa::capi::make_ok();
  });
}

void oa_pitch_result_free(oa_pitch_result* pitch) {
  if (!pitch) {
    return;
  }
  oa_free(pitch->f0_hz);
  oa_free(pitch->clarity);
  std::memset(pitch, 0, sizeof(*pitch));
}

void oa_vad_options_default(oa_vad_options* opt) {
  if (!opt) {
    return;
  }
  opt->frame_length = 400;
  opt->hop_length = 160;
  opt->energy_threshold = 0.01f;
  opt->adaptive = 1;
  opt->adaptive_percentile = 0.2f;
  opt->use_zcr = 0;
  opt->zcr_max = 0.35f;
}

oa_status oa_vad_energy(const oa_audio* audio, const oa_vad_options* opt, oa_vad_result* out) {
  if (!audio || !out) {
    return oa::capi::invalid_arg("oa_vad_energy: null");
  }
  std::memset(out, 0, sizeof(*out));

  oa::analysis::VadOptions vopt;
  if (opt) {
    if (opt->frame_length > 0) {
      vopt.frame_length = opt->frame_length;
    }
    if (opt->hop_length > 0) {
      vopt.hop_length = opt->hop_length;
    }
    if (opt->energy_threshold >= 0.f) {
      vopt.energy_threshold = opt->energy_threshold;
    }
    vopt.adaptive = opt->adaptive != 0;
    if (opt->adaptive_percentile >= 0.f) {
      vopt.adaptive_percentile = opt->adaptive_percentile;
    }
    vopt.use_zcr = opt->use_zcr != 0;
    if (opt->zcr_max > 0.f) {
      vopt.zcr_max = opt->zcr_max;
    }
  }

  OA_CAPI_TRY_STAT({
    auto vad = oa::analysis::vadEnergy(audio->buffer, vopt);
    if (!vad) {
      return oa::capi::from_status(vad.status());
    }

    const int n = static_cast<int>(vad->speech.size());
    auto* speech = static_cast<unsigned char*>(std::malloc(static_cast<std::size_t>(n)));
    auto* energy = static_cast<float*>(std::malloc(static_cast<std::size_t>(n) * sizeof(float)));
    if (!speech || !energy) {
      std::free(speech);
      std::free(energy);
      return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
    }
    for (int i = 0; i < n; ++i) {
      speech[i] = vad->speech[static_cast<std::size_t>(i)] ? 1 : 0;
      energy[i] = vad->energy[static_cast<std::size_t>(i)];
    }
    out->speech = speech;
    out->energy = energy;
    out->n_frames = n;
    out->hop_length = vad->hop_length;
    out->frame_length = vad->frame_length;
    out->sample_rate = vad->sample_rate;
    return oa::capi::make_ok();
  });
}

void oa_vad_result_free(oa_vad_result* vad) {
  if (!vad) {
    return;
  }
  oa_free(vad->speech);
  oa_free(vad->energy);
  std::memset(vad, 0, sizeof(*vad));
}

oa_status oa_speech_segments(const oa_vad_result* vad, int min_speech_frames, int pad_frames,
                             oa_time_segment** out_segments, int* out_count) {
  if (!vad || !out_segments || !out_count) {
    return oa::capi::invalid_arg("oa_speech_segments: null");
  }
  *out_segments = nullptr;
  *out_count = 0;
  if (vad->n_frames <= 0 || !vad->speech) {
    return oa::capi::make_ok();
  }

  if (min_speech_frames <= 0) {
    min_speech_frames = 3;
  }
  if (pad_frames < 0) {
    pad_frames = 0;
  }

  OA_CAPI_TRY_STAT({
    oa::analysis::VadResult cpp;
    cpp.speech.resize(static_cast<std::size_t>(vad->n_frames));
    cpp.energy.resize(static_cast<std::size_t>(vad->n_frames));
    for (int i = 0; i < vad->n_frames; ++i) {
      cpp.speech[static_cast<std::size_t>(i)] = vad->speech[i] != 0;
      cpp.energy[static_cast<std::size_t>(i)] = vad->energy ? vad->energy[i] : 0.f;
    }
    cpp.hop_length = vad->hop_length;
    cpp.frame_length = vad->frame_length;
    cpp.sample_rate = vad->sample_rate;

    auto segs = oa::analysis::speechSegments(cpp, min_speech_frames, pad_frames);
    if (segs.empty()) {
      return oa::capi::make_ok();
    }
    auto* arr = static_cast<oa_time_segment*>(
        std::malloc(segs.size() * sizeof(oa_time_segment)));
    if (!arr) {
      return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
    }
    for (std::size_t i = 0; i < segs.size(); ++i) {
      arr[i].start_sec = segs[i].start_sec;
      arr[i].end_sec = segs[i].end_sec;
    }
    *out_segments = arr;
    *out_count = static_cast<int>(segs.size());
    return oa::capi::make_ok();
  });
}


/* --- Spectral VAD --- */

void oa_spectral_vad_options_default(oa_spectral_vad_options* opt) {
  if (!opt) {
    return;
  }
  opt->n_fft = 512;
  opt->hop_length = 160;
  opt->noise_percentile = 0.1f;
  opt->level_threshold_db = 8.f;
  opt->periodicity_min = 0.5f;
  opt->strong_level_db = 20.f;
  opt->fmin = 80.f;
  opt->fmax = 400.f;
  opt->hangover_frames = 5;
}

oa_status oa_vad_spectral(const oa_audio* audio, const oa_spectral_vad_options* opt,
                          oa_spectral_vad_result* out) {
  if (!audio || !out) {
    return oa::capi::invalid_arg("oa_vad_spectral: null");
  }
  std::memset(out, 0, sizeof(*out));

  oa::analysis::SpectralVadOptions sopt;
  if (opt) {
    if (opt->n_fft > 0) {
      sopt.n_fft = opt->n_fft;
    }
    if (opt->hop_length > 0) {
      sopt.hop_length = opt->hop_length;
    }
    if (opt->noise_percentile > 0.f) {
      sopt.noise_percentile = opt->noise_percentile;
    }
    if (opt->level_threshold_db > 0.f) {
      sopt.level_threshold_db = opt->level_threshold_db;
    }
    if (opt->periodicity_min > 0.f) {
      sopt.periodicity_min = opt->periodicity_min;
    }
    if (opt->strong_level_db > 0.f) {
      sopt.strong_level_db = opt->strong_level_db;
    }
    if (opt->fmin > 0.f) {
      sopt.fmin = opt->fmin;
    }
    if (opt->fmax > sopt.fmin) {
      sopt.fmax = opt->fmax;
    }
    if (opt->hangover_frames >= 0) {
      sopt.hangover_frames = opt->hangover_frames;
    }
  }

  OA_CAPI_TRY_STAT({
    auto vad = oa::analysis::vadSpectral(audio->buffer, sopt);
    if (!vad) {
      return oa::capi::from_status(vad.status());
    }

    const int n = static_cast<int>(vad->speech.size());
    auto* speech = static_cast<unsigned char*>(std::malloc(static_cast<std::size_t>(n)));
    auto* level = static_cast<float*>(std::malloc(static_cast<std::size_t>(n) * sizeof(float)));
    auto* period = static_cast<float*>(std::malloc(static_cast<std::size_t>(n) * sizeof(float)));
    if (!speech || !level || !period) {
      std::free(speech);
      std::free(level);
      std::free(period);
      return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
    }
    for (int i = 0; i < n; ++i) {
      speech[i] = vad->speech[static_cast<std::size_t>(i)] ? 1 : 0;
      level[i] = vad->level_db[static_cast<std::size_t>(i)];
      period[i] = vad->periodicity[static_cast<std::size_t>(i)];
    }
    out->speech = speech;
    out->level_db = level;
    out->periodicity = period;
    out->n_frames = n;
    out->hop_length = vad->hop_length;
    out->frame_length = vad->frame_length;
    out->sample_rate = vad->sample_rate;
    out->noise_db = vad->noise_db;
    return oa::capi::make_ok();
  });
}

void oa_spectral_vad_result_free(oa_spectral_vad_result* vad) {
  if (!vad) {
    return;
  }
  std::free(vad->speech);
  std::free(vad->level_db);
  std::free(vad->periodicity);
  std::memset(vad, 0, sizeof(*vad));
}

oa_status oa_speech_segments_spectral(const oa_spectral_vad_result* vad, int min_speech_frames,
                                      int pad_frames, oa_time_segment** out_segments,
                                      int* out_count) {
  if (!vad || !out_segments || !out_count) {
    return oa::capi::invalid_arg("oa_speech_segments_spectral: null");
  }
  *out_segments = nullptr;
  *out_count = 0;
  if (!vad->speech || vad->n_frames <= 0) {
    return oa::capi::invalid_arg("oa_speech_segments_spectral: empty vad");
  }

  if (min_speech_frames <= 0) {
    min_speech_frames = 3;
  }
  if (pad_frames < 0) {
    pad_frames = 0;
  }

  OA_CAPI_TRY_STAT({
    oa::analysis::SpectralVadResult cpp;
    const std::size_t n = static_cast<std::size_t>(vad->n_frames);
    cpp.speech.resize(n);
    cpp.level_db.resize(n);
    cpp.periodicity.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
      cpp.speech[i] = vad->speech[i] != 0;
      cpp.level_db[i] = vad->level_db[i];
      cpp.periodicity[i] = vad->periodicity[i];
    }
    cpp.hop_length = vad->hop_length;
    cpp.frame_length = vad->frame_length;
    cpp.sample_rate = vad->sample_rate;

    auto segs = oa::analysis::speechSegments(cpp, min_speech_frames, pad_frames);
    if (segs.empty()) {
      return oa::capi::make_ok();
    }
    auto* arr = static_cast<oa_time_segment*>(std::malloc(segs.size() * sizeof(oa_time_segment)));
    if (!arr) {
      return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
    }
    for (std::size_t i = 0; i < segs.size(); ++i) {
      arr[i].start_sec = segs[i].start_sec;
      arr[i].end_sec = segs[i].end_sec;
    }
    *out_segments = arr;
    *out_count = static_cast<int>(segs.size());
    return oa::capi::make_ok();
  });
}

/* --- Blind SNR --- */

void oa_snr_options_default(oa_snr_options* opt) {
  if (!opt) {
    return;
  }
  opt->frame_length = 400;
  opt->hop_length = 160;
  opt->noise_percentile = 0.1f;
  opt->signal_percentile = 0.95f;
}

oa_status oa_estimate_snr(const oa_audio* audio, const oa_snr_options* opt, oa_snr_result* out) {
  if (!audio || !out) {
    return oa::capi::invalid_arg("oa_estimate_snr: null");
  }
  std::memset(out, 0, sizeof(*out));

  oa::analysis::SnrOptions sopt;
  if (opt) {
    if (opt->frame_length > 0) {
      sopt.frame_length = opt->frame_length;
    }
    if (opt->hop_length > 0) {
      sopt.hop_length = opt->hop_length;
    }
    if (opt->noise_percentile > 0.f) {
      sopt.noise_percentile = opt->noise_percentile;
    }
    if (opt->signal_percentile > 0.f) {
      sopt.signal_percentile = opt->signal_percentile;
    }
  }

  OA_CAPI_TRY_STAT({
    auto snr = oa::analysis::estimateSnr(audio->buffer, sopt);
    if (!snr) {
      return oa::capi::from_status(snr.status());
    }

    const int n = static_cast<int>(snr->frame_db.size());
    auto* frame_db = static_cast<float*>(std::malloc(static_cast<std::size_t>(n) * sizeof(float)));
    if (!frame_db) {
      return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
    }
    for (int i = 0; i < n; ++i) {
      frame_db[i] = snr->frame_db[static_cast<std::size_t>(i)];
    }
    out->snr_db = snr->snr_db;
    out->signal_db = snr->signal_db;
    out->noise_db = snr->noise_db;
    out->frame_db = frame_db;
    out->n_frames = n;
    return oa::capi::make_ok();
  });
}

void oa_snr_result_free(oa_snr_result* r) {
  if (!r) {
    return;
  }
  std::free(r->frame_db);
  std::memset(r, 0, sizeof(*r));
}

/* --- Silence / non-silence segmentation --- */

void oa_silence_options_default(oa_silence_options* opt) {
  if (!opt) {
    return;
  }
  opt->frame_length = 400;
  opt->hop_length = 160;
  opt->top_db = 60.f;
}

oa_status oa_nonsilent_segments(const oa_audio* audio, const oa_silence_options* opt,
                                oa_time_segment** out_segments, int* out_count) {
  if (!audio || !out_segments || !out_count) {
    return oa::capi::invalid_arg("oa_nonsilent_segments: null");
  }
  *out_segments = nullptr;
  *out_count = 0;

  oa::analysis::SilenceOptions sopt;
  if (opt) {
    if (opt->frame_length > 0) {
      sopt.frame_length = opt->frame_length;
    }
    if (opt->hop_length > 0) {
      sopt.hop_length = opt->hop_length;
    }
    if (opt->top_db > 0.f) {
      sopt.top_db = opt->top_db;
    }
  }

  OA_CAPI_TRY_STAT({
    auto segs = oa::analysis::nonsilentSegments(audio->buffer, sopt);
    if (!segs) {
      return oa::capi::from_status(segs.status());
    }
    if (segs->empty()) {
      return oa::capi::make_ok();
    }
    auto* arr = static_cast<oa_time_segment*>(std::malloc(segs->size() * sizeof(oa_time_segment)));
    if (!arr) {
      return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
    }
    for (std::size_t i = 0; i < segs->size(); ++i) {
      arr[i].start_sec = (*segs)[i].start_sec;
      arr[i].end_sec = (*segs)[i].end_sec;
    }
    *out_segments = arr;
    *out_count = static_cast<int>(segs->size());
    return oa::capi::make_ok();
  });
}

/* --- Onset detection --- */

void oa_onset_options_default(oa_onset_options* opt) {
  if (!opt) {
    return;
  }
  opt->n_fft = 512;
  opt->hop_length = 160;
  opt->n_mels = 40;
  opt->delta = 3.f;
  opt->pre_max = 3;
  opt->post_max = 3;
  opt->pre_avg = 10;
  opt->post_avg = 10;
  opt->wait = 3;
}

oa_status oa_detect_onsets(const oa_audio* audio, const oa_onset_options* opt, double** out_times,
                           int* out_count) {
  if (!audio || !out_times || !out_count) {
    return oa::capi::invalid_arg("oa_detect_onsets: null");
  }
  *out_times = nullptr;
  *out_count = 0;

  oa::analysis::OnsetOptions oopt;
  if (opt) {
    if (opt->n_fft > 0) {
      oopt.n_fft = opt->n_fft;
    }
    if (opt->hop_length > 0) {
      oopt.hop_length = opt->hop_length;
    }
    if (opt->n_mels > 0) {
      oopt.n_mels = opt->n_mels;
    }
    if (opt->delta > 0.f) {
      oopt.delta = opt->delta;
    }
    if (opt->pre_max > 0) {
      oopt.pre_max = opt->pre_max;
    }
    if (opt->post_max > 0) {
      oopt.post_max = opt->post_max;
    }
    if (opt->pre_avg > 0) {
      oopt.pre_avg = opt->pre_avg;
    }
    if (opt->post_avg > 0) {
      oopt.post_avg = opt->post_avg;
    }
    if (opt->wait > 0) {
      oopt.wait = opt->wait;
    }
  }

  OA_CAPI_TRY_STAT({
    auto onsets = oa::analysis::detectOnsets(audio->buffer, oopt);
    if (!onsets) {
      return oa::capi::from_status(onsets.status());
    }
    if (onsets->empty()) {
      return oa::capi::make_ok();
    }
    auto* arr = static_cast<double*>(std::malloc(onsets->size() * sizeof(double)));
    if (!arr) {
      return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
    }
    for (std::size_t i = 0; i < onsets->size(); ++i) {
      arr[i] = (*onsets)[i];
    }
    *out_times = arr;
    *out_count = static_cast<int>(onsets->size());
    return oa::capi::make_ok();
  });
}

}  // extern "C"
