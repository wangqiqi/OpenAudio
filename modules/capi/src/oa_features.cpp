#include <oa/capi/oa_features.h>

#include "capi_internal.hpp"

#include <oa/features/features.hpp>

#include <cstdlib>
#include <cstring>
#include <functional>

extern "C" {

void oa_mel_options_default(oa_mel_options* opt) {
  if (!opt) {
    return;
  }
  opt->n_fft = 512;
  opt->hop_length = 160;
  opt->n_mels = 80;
  opt->log_mel = 1;
  opt->win_length = 0;   /* => n_fft */
  opt->window = OA_WINDOW_HANN;
  opt->center = 1;
  opt->fmin = 0.f;
  opt->fmax = 0.f;       /* => sample_rate/2 */
  opt->power = 1;
}

oa_status oa_mel_spectrogram(const oa_audio* audio, const oa_mel_options* opt, oa_mel* out) {
  if (!audio || !out) {
    return oa::capi::invalid_arg("oa_mel_spectrogram: null");
  }
  out->data = nullptr;
  out->n_frames = 0;
  out->n_mels = 0;

  oa::features::MelOptions mopt;
  if (opt) {
    mopt.n_fft = opt->n_fft > 0 ? opt->n_fft : 512;
    mopt.hop_length = opt->hop_length > 0 ? opt->hop_length : 160;
    mopt.n_mels = opt->n_mels > 0 ? opt->n_mels : 80;
    mopt.log_mel = opt->log_mel != 0;
    mopt.win_length = opt->win_length;
    if (opt->window >= 0 && opt->window <= 2) {
      mopt.window = static_cast<oa::dsp::WindowType>(opt->window);
    }
    mopt.center = opt->center != 0;
    if (opt->fmin > 0.f) {
      mopt.fmin = opt->fmin;
    }
    if (opt->fmax > 0.f) {
      mopt.fmax = opt->fmax;
    }
    mopt.power = opt->power != 0;
  }

  OA_CAPI_TRY_STAT({
    auto mel = oa::features::melSpectrogram(audio->buffer, mopt);
    if (!mel) {
      return oa::capi::from_status(mel.status());
    }

    const std::size_t n = mel->data.size();
    float* buf = static_cast<float*>(std::malloc(n * sizeof(float)));
    if (!buf) {
      return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
    }
    std::memcpy(buf, mel->data.data(), n * sizeof(float));
    out->data = buf;
    out->n_frames = mel->n_frames;
    out->n_mels = mel->n_bins;
    return oa::capi::make_ok();
  });
}

void oa_mel_free(oa_mel* mel) {
  if (!mel) {
    return;
  }
  oa_free(mel->data);
  mel->data = nullptr;
  mel->n_frames = 0;
  mel->n_mels = 0;
}


/* --- MFCC --- */

void oa_mfcc_options_default(oa_mfcc_options* opt) {
  if (!opt) {
    return;
  }
  oa_mel_options_default(&opt->mel);
  opt->n_mfcc = 13;
}

/* --- Spectral descriptors / frontend helpers --- */

namespace {

oa::StatusOr<oa::Spectrogram> c_spec_to_cpp(const oa_spectrogram* spec) {
  if (!spec || !spec->data || spec->n_frames <= 0 || spec->n_bins <= 0) {
    return oa::Status::error(oa::StatusCode::InvalidArg, "null or empty spectrogram");
  }
  oa::Spectrogram cpp;
  const std::size_t n = static_cast<std::size_t>(spec->n_frames) * static_cast<std::size_t>(spec->n_bins);
  cpp.data.assign(spec->data, spec->data + n);
  cpp.n_frames = spec->n_frames;
  cpp.n_bins = spec->n_bins;
  cpp.hop_length = spec->hop_length;
  cpp.n_fft = spec->n_fft;
  cpp.source_format = oa::AudioFormat{spec->sample_rate, 1};
  return cpp;
}

oa_status fill_out_spectrogram(const oa::Spectrogram& from, oa_spectrogram* out) {
  const std::size_t n = from.data.size();
  auto* data = static_cast<float*>(std::malloc(n * sizeof(float)));
  if (!data) {
    return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
  }
  std::memcpy(data, from.data.data(), n * sizeof(float));
  out->data = data;
  out->n_frames = from.n_frames;
  out->n_bins = from.n_bins;
  out->hop_length = from.hop_length;
  out->n_fft = from.n_fft;
  out->sample_rate = from.source_format.sample_rate;
  return oa::capi::make_ok();
}

oa_status descriptor_call(const oa_spectrogram* spec, float** out, int* out_count,
                          const std::function<oa::StatusOr<std::vector<float>>(const oa::Spectrogram&)>& fn) {
  if (!out || !out_count) {
    return oa::capi::invalid_arg("descriptor: null out");
  }
  *out = nullptr;
  *out_count = 0;
  OA_CAPI_TRY_STAT({
    auto cpp = c_spec_to_cpp(spec);
    if (!cpp) {
      return oa::capi::from_status(cpp.status());
    }
    auto values = fn(*cpp);
    if (!values) {
      return oa::capi::from_status(values.status());
    }
    const int n = static_cast<int>(values->size());
    auto* arr = static_cast<float*>(std::malloc(static_cast<std::size_t>(n) * sizeof(float)));
    if (!arr) {
      return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
    }
    for (int i = 0; i < n; ++i) {
      arr[i] = (*values)[static_cast<std::size_t>(i)];
    }
    *out = arr;
    *out_count = n;
    return oa::capi::make_ok();
  });
}

}  // namespace

oa_status oa_mfcc(const oa_audio* audio, const oa_mfcc_options* opt, oa_spectrogram* out) {
  if (!audio || !out) {
    return oa::capi::invalid_arg("oa_mfcc: null");
  }
  std::memset(out, 0, sizeof(*out));
  oa::features::MfccOptions mopt;
  if (opt) {
    const oa_mel_options* m = &opt->mel;
    mopt.mel.n_fft = m->n_fft > 0 ? m->n_fft : 512;
    mopt.mel.hop_length = m->hop_length > 0 ? m->hop_length : 160;
    mopt.mel.n_mels = m->n_mels > 0 ? m->n_mels : 80;
    mopt.mel.log_mel = m->log_mel != 0;
    mopt.mel.win_length = m->win_length;
    if (m->window >= 0 && m->window <= 2) {
      mopt.mel.window = static_cast<oa::dsp::WindowType>(m->window);
    }
    mopt.mel.center = m->center != 0;
    if (m->fmin > 0.f) {
      mopt.mel.fmin = m->fmin;
    }
    if (m->fmax > 0.f) {
      mopt.mel.fmax = m->fmax;
    }
    mopt.mel.power = m->power != 0;
    if (opt->n_mfcc > 0) {
      mopt.n_mfcc = opt->n_mfcc;
    }
  }
  OA_CAPI_TRY_STAT({
    auto result = oa::features::mfcc(audio->buffer, mopt);
    if (!result) {
      return oa::capi::from_status(result.status());
    }
    return fill_out_spectrogram(*result, out);
  });
}

oa_status oa_spectral_centroid(const oa_spectrogram* spec, float** out, int* out_count) {
  return descriptor_call(spec, out, out_count, oa::features::spectral_centroid);
}

oa_status oa_spectral_bandwidth(const oa_spectrogram* spec, float** out, int* out_count) {
  return descriptor_call(spec, out, out_count, oa::features::spectral_bandwidth);
}

oa_status oa_spectral_rolloff(const oa_spectrogram* spec, float percent, float** out,
                              int* out_count) {
  if (!(percent > 0.f && percent <= 1.f)) {
    return oa::capi::invalid_arg("oa_spectral_rolloff: percent must lie in (0, 1]");
  }
  return descriptor_call(spec, out, out_count,
                         [percent](const oa::Spectrogram& s) {
                           return oa::features::spectral_rolloff(s, percent);
                         });
}

oa_status oa_spectral_flatness(const oa_spectrogram* spec, float** out, int* out_count) {
  return descriptor_call(spec, out, out_count, oa::features::spectral_flatness);
}

oa_status oa_spectral_flux(const oa_spectrogram* spec, float** out, int* out_count) {
  return descriptor_call(spec, out, out_count, oa::features::spectral_flux);
}

oa_status oa_delta(const oa_spectrogram* feats, int width, oa_spectrogram* out) {
  if (!feats || !out) {
    return oa::capi::invalid_arg("oa_delta: null");
  }
  OA_CAPI_TRY_STAT({
    std::memset(out, 0, sizeof(*out));
    auto cpp = c_spec_to_cpp(feats);
    if (!cpp) {
      return oa::capi::from_status(cpp.status());
    }
    auto result = oa::features::delta(*cpp, width > 0 ? width : 2);
    if (!result) {
      return oa::capi::from_status(result.status());
    }
    return fill_out_spectrogram(*result, out);
  });
}

oa_status oa_fbank_from_spectrogram(const oa_spectrogram* spec, int n_filters, float fmin,
                                    float fmax, oa_spectrogram* out) {
  if (!spec || !out) {
    return oa::capi::invalid_arg("oa_fbank_from_spectrogram: null");
  }
  OA_CAPI_TRY_STAT({
    std::memset(out, 0, sizeof(*out));
    auto cpp = c_spec_to_cpp(spec);
    if (!cpp) {
      return oa::capi::from_status(cpp.status());
    }
    auto result = oa::features::fbankFromSpectrogram(*cpp, n_filters, fmin, fmax);
    if (!result) {
      return oa::capi::from_status(result.status());
    }
    return fill_out_spectrogram(*result, out);
  });
}

oa_status oa_power_to_db(const oa_spectrogram* spec, float amin, float top_db,
                         oa_spectrogram* out) {
  if (!spec || !out) {
    return oa::capi::invalid_arg("oa_power_to_db: null");
  }
  OA_CAPI_TRY_STAT({
    std::memset(out, 0, sizeof(*out));
    auto cpp = c_spec_to_cpp(spec);
    if (!cpp) {
      return oa::capi::from_status(cpp.status());
    }
    if (amin <= 0.f) {
      amin = 1e-10f;
    }
    if (top_db <= 0.f) {
      top_db = 80.f;
    }
    auto result = oa::features::power_to_db(*cpp, amin, top_db);
    if (!result) {
      return oa::capi::from_status(result.status());
    }
    return fill_out_spectrogram(*result, out);
  });
}

oa_status oa_db_to_power(const oa_spectrogram* spec, oa_spectrogram* out) {
  if (!spec || !out) {
    return oa::capi::invalid_arg("oa_db_to_power: null");
  }
  OA_CAPI_TRY_STAT({
    std::memset(out, 0, sizeof(*out));
    auto cpp = c_spec_to_cpp(spec);
    if (!cpp) {
      return oa::capi::from_status(cpp.status());
    }
    auto result = oa::features::db_to_power(*cpp);
    if (!result) {
      return oa::capi::from_status(result.status());
    }
    return fill_out_spectrogram(*result, out);
  });
}

oa_status oa_cmvn(const oa_spectrogram* feats, int variance_normalize, oa_spectrogram* out) {
  if (!feats || !out) {
    return oa::capi::invalid_arg("oa_cmvn: null");
  }
  OA_CAPI_TRY_STAT({
    std::memset(out, 0, sizeof(*out));
    auto cpp = c_spec_to_cpp(feats);
    if (!cpp) {
      return oa::capi::from_status(cpp.status());
    }
    auto result = oa::features::cmvn(*cpp, variance_normalize != 0);
    if (!result) {
      return oa::capi::from_status(result.status());
    }
    return fill_out_spectrogram(*result, out);
  });
}

}  // extern "C"
