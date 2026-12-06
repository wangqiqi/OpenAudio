#include <oa/capi/oa_analysis.h>

#include "capi_internal.hpp"

#include <oa/analysis/analysis.hpp>

#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" {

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

  if (min_speech_frames <= 0) {
    min_speech_frames = 3;
  }
  if (pad_frames < 0) {
    pad_frames = 0;
  }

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
}

}  // extern "C"
