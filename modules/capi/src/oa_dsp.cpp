#include <oa/capi/oa_dsp.h>

#include "capi_internal.hpp"

#include <oa/dsp/dsp.hpp>

#include <cstdlib>
#include <new>
#include <utility>

// Real definitions of the opaque stream handles declared in oa_dsp.h.
struct oa_stft_stream {
  oa::dsp::StftStream stream;
};

struct oa_istft_stream {
  oa::dsp::IstftStream stream;
};

namespace {

oa::dsp::StftOptions to_options(const oa_stft_options* opt) {
  oa::dsp::StftOptions out;
  if (opt) {
    if (opt->n_fft > 0) {
      out.n_fft = opt->n_fft;
    }
    if (opt->hop_length > 0) {
      out.hop_length = opt->hop_length;
    }
    out.win_length = opt->win_length;
    if (opt->window >= 0 && opt->window <= 2) {
      out.window = static_cast<oa::dsp::WindowType>(opt->window);
    }
    out.center = opt->center != 0;
  }
  return out;
}

oa_status fill_spectrogram(const oa::Spectrogram& spec, oa_spectrogram* out) {
  const std::size_t n = spec.data.size();
  auto* data = static_cast<float*>(std::malloc(n * sizeof(float)));
  if (!data) {
    return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
  }
  std::memcpy(data, spec.data.data(), n * sizeof(float));
  out->data = data;
  out->n_frames = spec.n_frames;
  out->n_bins = spec.n_bins;
  out->hop_length = spec.hop_length;
  out->n_fft = spec.n_fft;
  out->sample_rate = spec.source_format.sample_rate;
  return oa::capi::make_ok();
}

void free_members(oa_spectrogram* spec) {
  if (spec && spec->data) {
    oa_free(spec->data);
    spec->data = nullptr;
  }
}

}  // namespace

extern "C" {

void oa_stft_options_default(oa_stft_options* opt) {
  if (!opt) {
    return;
  }
  opt->n_fft = 512;
  opt->hop_length = 160;
  opt->win_length = 0;
  opt->window = OA_WINDOW_HANN;
  opt->center = 1;
}

oa_status oa_stft(const oa_audio* audio, const oa_stft_options* opt, oa_spectrogram* out) {
  if (!audio || !out) {
    return oa::capi::invalid_arg("oa_stft: null");
  }
  OA_CAPI_TRY_STAT({
    std::memset(out, 0, sizeof(*out));
    auto spec = oa::dsp::stft(audio->buffer, to_options(opt));
    if (!spec.ok()) {
      return oa::capi::from_status(spec.status());
    }
    return fill_spectrogram(*spec, out);
  });
}

void oa_spectrogram_free(oa_spectrogram* spec) {
  if (!spec) {
    return;
  }
  free_members(spec);
  spec->n_frames = 0;
  spec->n_bins = 0;
}

oa_status oa_stft_complex(const oa_audio* audio, const oa_stft_options* opt,
                          oa_complex_spec* out) {
  if (!audio || !out) {
    return oa::capi::invalid_arg("oa_stft_complex: null");
  }
  OA_CAPI_TRY_STAT({
    std::memset(out, 0, sizeof(*out));
    oa::dsp::StftOptions o = to_options(opt);
    auto spec = oa::dsp::stft_complex(audio->buffer, o);
    if (!spec.ok()) {
      return oa::capi::from_status(spec.status());
    }
    const std::size_t n = spec->re.size();
    auto* re = static_cast<float*>(std::malloc(n * sizeof(float)));
    auto* im = static_cast<float*>(std::malloc(n * sizeof(float)));
    if (!re || !im) {
      std::free(re);
      std::free(im);
      return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
    }
    std::memcpy(re, spec->re.data(), n * sizeof(float));
    std::memcpy(im, spec->im.data(), n * sizeof(float));
    out->re = re;
    out->im = im;
    out->n_frames = spec->n_frames;
    out->n_bins = spec->n_bins;
    out->hop_length = spec->hop_length;
    out->n_fft = spec->n_fft;
    out->win_length = spec->win_length;
    out->window = static_cast<int>(spec->window);
    out->center = spec->center ? 1 : 0;
    out->sample_rate = spec->source_format.sample_rate;
    return oa::capi::make_ok();
  });
}

oa_audio* oa_istft(const oa_complex_spec* spec) {
  // n_frames/n_bins come straight from caller memory; a negative int
  // static_cast<size_t>'s to a huge value and the assigns below would
  // read far past the buffers. Same guard as oa_istft_channels.
  // (review-2026-12 FB-5; structures must come from oa_stft_complex.)
  if (!spec || !spec->re || !spec->im || spec->n_frames <= 0 || spec->n_bins <= 0) {
    return nullptr;
  }
  oa::dsp::ComplexSpectrogram cpp;
  cpp.n_frames = spec->n_frames;
  cpp.n_bins = spec->n_bins;
  cpp.hop_length = spec->hop_length;
  cpp.n_fft = spec->n_fft;
  cpp.win_length = spec->win_length;
  cpp.window = (spec->window >= 0 && spec->window <= 2)
                   ? static_cast<oa::dsp::WindowType>(spec->window)
                   : oa::dsp::WindowType::Hann;
  cpp.center = spec->center != 0;
  cpp.source_format = oa::AudioFormat{spec->sample_rate > 0 ? spec->sample_rate : 16000, 1};
  OA_CAPI_TRY_HANDLE({
    const std::size_t n =
        static_cast<std::size_t>(cpp.n_frames) * static_cast<std::size_t>(cpp.n_bins);
    cpp.re.assign(spec->re, spec->re + n);
    cpp.im.assign(spec->im, spec->im + n);

    auto audio = oa::dsp::istft(cpp);
    if (!audio.ok()) {
      return nullptr;
    }
    auto* out = new oa_audio;
    out->buffer = std::move(*audio);
    return out;
  });
}

void oa_complex_spec_free(oa_complex_spec* spec) {
  if (!spec) {
    return;
  }
  if (spec->re) {
    oa_free(spec->re);
  }
  if (spec->im) {
    oa_free(spec->im);
  }
  spec->re = nullptr;
  spec->im = nullptr;
  spec->n_frames = 0;
  spec->n_bins = 0;
}

oa_stft_stream* oa_stft_stream_create(int n_fft, int hop_length, int win_length, int window,
                                      int center) {
  oa::dsp::StftOptions opt;
  opt.n_fft = n_fft;
  opt.hop_length = hop_length;
  opt.win_length = win_length;
  if (window >= 0 && window <= 2) {
    opt.window = static_cast<oa::dsp::WindowType>(window);
  }
  opt.center = center != 0;
  OA_CAPI_TRY_HANDLE({
    auto stream = oa::dsp::StftStream::create(opt);
    if (!stream.ok()) {
      return nullptr;
    }
    auto* out = new oa_stft_stream;
    out->stream = std::move(*stream);
    return out;
  });
}

oa_status oa_stft_stream_push(oa_stft_stream* stream, const float* mono, int n,
                              oa_spectrogram* out) {
  if (!stream || !out || (n > 0 && !mono)) {
    return oa::capi::invalid_arg("oa_stft_stream_push: null");
  }
  OA_CAPI_TRY_STAT({
    std::memset(out, 0, sizeof(*out));
    oa::Spectrogram frames;
    auto st = stream->stream.push(mono, n, &frames);
    if (!st.ok()) {
      return oa::capi::from_status(st);
    }
    return fill_spectrogram(frames, out);
  });
}

oa_status oa_stft_stream_flush(oa_stft_stream* stream, oa_spectrogram* out) {
  if (!stream || !out) {
    return oa::capi::invalid_arg("oa_stft_stream_flush: null");
  }
  OA_CAPI_TRY_STAT({
    std::memset(out, 0, sizeof(*out));
    oa::Spectrogram frames;
    auto st = stream->stream.flush(&frames);
    if (!st.ok()) {
      return oa::capi::from_status(st);
    }
    return fill_spectrogram(frames, out);
  });
}

void oa_stft_stream_destroy(oa_stft_stream* stream) { delete stream; }

oa_istft_stream* oa_istft_stream_create(int n_fft, int hop_length, int win_length, int window,
                                        int sample_rate) {
  OA_CAPI_TRY_HANDLE({
    auto stream = oa::dsp::IstftStream::create(
        n_fft, hop_length, win_length,
        (window >= 0 && window <= 2) ? static_cast<oa::dsp::WindowType>(window)
                                     : oa::dsp::WindowType::Hann,
        sample_rate);
    if (!stream.ok()) {
      return nullptr;
    }
    auto* out = new oa_istft_stream;
    out->stream = std::move(*stream);
    return out;
  });
}

oa_status oa_istft_stream_push(oa_istft_stream* stream, const float* re, const float* im,
                               float** out_samples, int* out_count) {
  if (!stream || !re || !im || !out_samples || !out_count) {
    return oa::capi::invalid_arg("oa_istft_stream_push: null");
  }
  *out_samples = nullptr;
  *out_count = 0;
  OA_CAPI_TRY_STAT({
    std::vector<float> samples;
    auto st = stream->stream.push(re, im, &samples);
    if (!st.ok()) {
      return oa::capi::from_status(st);
    }
    if (samples.empty()) {
      return oa::capi::make_ok();
    }
    auto* data = static_cast<float*>(std::malloc(samples.size() * sizeof(float)));
    if (!data) {
      return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
    }
    std::memcpy(data, samples.data(), samples.size() * sizeof(float));
    *out_samples = data;
    *out_count = static_cast<int>(samples.size());
    return oa::capi::make_ok();
  });
}

oa_status oa_istft_stream_flush(oa_istft_stream* stream, float** out_samples, int* out_count) {
  if (!stream || !out_samples || !out_count) {
    return oa::capi::invalid_arg("oa_istft_stream_flush: null");
  }
  *out_samples = nullptr;
  *out_count = 0;
  OA_CAPI_TRY_STAT({
    std::vector<float> samples;
    auto st = stream->stream.flush(&samples);
    if (!st.ok()) {
      return oa::capi::from_status(st);
    }
    if (samples.empty()) {
      return oa::capi::make_ok();
    }
    auto* data = static_cast<float*>(std::malloc(samples.size() * sizeof(float)));
    if (!data) {
      return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
    }
    std::memcpy(data, samples.data(), samples.size() * sizeof(float));
    *out_samples = data;
    *out_count = static_cast<int>(samples.size());
    return oa::capi::make_ok();
  });
}

void oa_istft_stream_destroy(oa_istft_stream* stream) { delete stream; }


/* --- Filters --- */

static oa_status biquad_design(int sample_rate, double f, double q, double gain_db, int kind,
                               oa_biquad_coeffs* out) {
  if (!out) {
    return oa::capi::invalid_arg("oa_biquad: null out");
  }
  if (sample_rate <= 0 || f <= 0) {
    return oa::capi::invalid_arg("oa_biquad: bad rate or frequency");
  }
  OA_CAPI_TRY_STAT({
    const double qq = q > 0 ? q : 0.707;
    oa::dsp::BiquadCoeffs c;
    oa::StatusOr<oa::dsp::BiquadCoeffs> r(
        oa::Status::error(oa::StatusCode::InvalidArg, "oa_biquad: bad kind"));
    switch (kind) {
      case 0: r = oa::dsp::biquad_lowpass(sample_rate, f, qq); break;
      case 1: r = oa::dsp::biquad_highpass(sample_rate, f, qq); break;
      case 2: r = oa::dsp::biquad_bandpass(sample_rate, f, qq); break;
      case 3: r = oa::dsp::biquad_notch(sample_rate, f, qq); break;
      case 4: r = oa::dsp::biquad_peaking(sample_rate, f, qq, gain_db); break;
      case 5: r = oa::dsp::biquad_lowshelf(sample_rate, f, gain_db); break;
      case 6: r = oa::dsp::biquad_highshelf(sample_rate, f, gain_db); break;
      default: return oa::capi::invalid_arg("oa_biquad: bad kind");
    }
    if (!r) {
      return oa::capi::from_status(r.status());
    }
    c = *r;
    out->b0 = c.b0;
    out->b1 = c.b1;
    out->b2 = c.b2;
    out->a1 = c.a1;
    out->a2 = c.a2;
    return oa::capi::make_ok();
  });
}

oa_status oa_biquad_lowpass(int sample_rate, double cutoff_hz, double q, oa_biquad_coeffs* out) {
  return biquad_design(sample_rate, cutoff_hz, q, 0.0, 0, out);
}
oa_status oa_biquad_highpass(int sample_rate, double cutoff_hz, double q, oa_biquad_coeffs* out) {
  return biquad_design(sample_rate, cutoff_hz, q, 0.0, 1, out);
}
oa_status oa_biquad_bandpass(int sample_rate, double center_hz, double q, oa_biquad_coeffs* out) {
  return biquad_design(sample_rate, center_hz, q, 0.0, 2, out);
}
oa_status oa_biquad_notch(int sample_rate, double center_hz, double q, oa_biquad_coeffs* out) {
  return biquad_design(sample_rate, center_hz, q, 0.0, 3, out);
}
oa_status oa_biquad_peaking(int sample_rate, double center_hz, double q, double gain_db,
                            oa_biquad_coeffs* out) {
  return biquad_design(sample_rate, center_hz, q, gain_db, 4, out);
}
oa_status oa_biquad_lowshelf(int sample_rate, double cutoff_hz, double gain_db,
                             oa_biquad_coeffs* out) {
  return biquad_design(sample_rate, cutoff_hz, 0.0, gain_db, 5, out);
}
oa_status oa_biquad_highshelf(int sample_rate, double cutoff_hz, double gain_db,
                              oa_biquad_coeffs* out) {
  return biquad_design(sample_rate, cutoff_hz, 0.0, gain_db, 6, out);
}

static oa_audio* wrap_buffer(oa::StatusOr<oa::AudioBuffer> result) {
  if (!result.ok()) {
    return nullptr;
  }
  OA_CAPI_TRY_HANDLE({
    auto* out = new oa_audio;
    out->buffer = std::move(*result);
    return out;
  });
}

oa_audio* oa_apply_biquad(const oa_audio* audio, const oa_biquad_coeffs* coeffs, int stages) {
  if (!audio || !coeffs) {
    return nullptr;
  }
  OA_CAPI_TRY_HANDLE({
    oa::dsp::BiquadCoeffs c;
    c.b0 = coeffs->b0;
    c.b1 = coeffs->b1;
    c.b2 = coeffs->b2;
    c.a1 = coeffs->a1;
    c.a2 = coeffs->a2;
    return wrap_buffer(oa::dsp::apply_biquad(audio->buffer, c, stages > 0 ? stages : 1));
  });
}

oa_audio* oa_apply_fir(const oa_audio* audio, const float* taps, int n_taps) {
  if (!audio || !taps || n_taps <= 0) {
    return nullptr;
  }
  OA_CAPI_TRY_HANDLE({
    return wrap_buffer(
        oa::dsp::apply_fir(audio->buffer, std::vector<float>(taps, taps + n_taps)));
  });
}

oa_audio* oa_fft_convolve(const oa_audio* audio, const float* kernel, int n_kernel) {
  if (!audio || !kernel || n_kernel <= 0) {
    return nullptr;
  }
  OA_CAPI_TRY_HANDLE({
    return wrap_buffer(
        oa::dsp::fft_convolve(audio->buffer, std::vector<float>(kernel, kernel + n_kernel)));
  });
}

/* --- Multichannel STFT --- */

oa_status oa_stft_channels(const oa_audio* audio, const oa_stft_options* opt, oa_spectrogram** out,
                           int* out_count) {
  if (!audio || !out || !out_count) {
    return oa::capi::invalid_arg("oa_stft_channels: null");
  }
  *out = nullptr;
  *out_count = 0;
  OA_CAPI_TRY_STAT({
    auto specs = oa::dsp::stft_channels(audio->buffer, to_options(opt));
    if (!specs) {
      return oa::capi::from_status(specs.status());
    }
    const int n = static_cast<int>(specs->size());
    auto* arr = static_cast<oa_spectrogram*>(std::calloc(static_cast<std::size_t>(n), sizeof(oa_spectrogram)));
    if (!arr) {
      return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
    }
    for (int i = 0; i < n; ++i) {
      const oa_status st = fill_spectrogram((*specs)[static_cast<std::size_t>(i)], &arr[i]);
      if (!oa_status_ok(&st)) {
        for (int k = 0; k < i; ++k) {
          free_members(&arr[k]);
        }
        std::free(arr);
        return st;
      }
    }
    *out = arr;
    *out_count = n;
    return oa::capi::make_ok();
  });
}

oa_status oa_stft_complex_channels(const oa_audio* audio, const oa_stft_options* opt,
                                   oa_complex_spec** out, int* out_count) {
  if (!audio || !out || !out_count) {
    return oa::capi::invalid_arg("oa_stft_complex_channels: null");
  }
  *out = nullptr;
  *out_count = 0;
  OA_CAPI_TRY_STAT({
    auto specs = oa::dsp::stft_complex_channels(audio->buffer, to_options(opt));
    if (!specs) {
      return oa::capi::from_status(specs.status());
    }
    const int n = static_cast<int>(specs->size());
    auto* arr = static_cast<oa_complex_spec*>(std::calloc(static_cast<std::size_t>(n), sizeof(oa_complex_spec)));
    if (!arr) {
      return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
    }
    for (int i = 0; i < n; ++i) {
      const oa::dsp::ComplexSpectrogram& cs = (*specs)[static_cast<std::size_t>(i)];
      const std::size_t nvals = static_cast<std::size_t>(cs.n_frames) * static_cast<std::size_t>(cs.n_bins);
      auto* re = static_cast<float*>(std::malloc(nvals * sizeof(float)));
      auto* im = static_cast<float*>(std::malloc(nvals * sizeof(float)));
      if (!re || !im) {
        std::free(re);
        std::free(im);
        for (int k = 0; k < i; ++k) {
          oa_complex_spec_free(&arr[k]);
        }
        std::free(arr);
        return oa::capi::from_status(oa::Status::error(oa::StatusCode::OutOfMemory, "oom"));
      }
      std::memcpy(re, cs.re.data(), nvals * sizeof(float));
      std::memcpy(im, cs.im.data(), nvals * sizeof(float));
      arr[i].re = re;
      arr[i].im = im;
      arr[i].n_frames = cs.n_frames;
      arr[i].n_bins = cs.n_bins;
      arr[i].hop_length = cs.hop_length;
      arr[i].n_fft = cs.n_fft;
      arr[i].win_length = cs.win_length;
      arr[i].window = static_cast<int>(cs.window);
      arr[i].center = cs.center ? 1 : 0;
      arr[i].sample_rate = cs.source_format.sample_rate;
    }
    *out = arr;
    *out_count = n;
    return oa::capi::make_ok();
  });
}

oa_status oa_istft_channels(const oa_complex_spec* channels, int count, oa_audio** out) {
  if (!channels || count <= 0 || !out) {
    return oa::capi::invalid_arg("oa_istft_channels: null or empty");
  }
  *out = nullptr;
  OA_CAPI_TRY_STAT({
    std::vector<oa::dsp::ComplexSpectrogram> cpp;
    cpp.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
      oa::dsp::ComplexSpectrogram cs;
      const oa_complex_spec& c = channels[i];
      if (!c.re || !c.im || c.n_frames <= 0 || c.n_bins <= 0) {
        return oa::capi::invalid_arg("oa_istft_channels: bad channel entry");
      }
      const std::size_t nvals = static_cast<std::size_t>(c.n_frames) * static_cast<std::size_t>(c.n_bins);
      cs.re.assign(c.re, c.re + nvals);
      cs.im.assign(c.im, c.im + nvals);
      cs.n_frames = c.n_frames;
      cs.n_bins = c.n_bins;
      cs.hop_length = c.hop_length;
      cs.n_fft = c.n_fft;
      cs.win_length = c.win_length;
      cs.window = static_cast<oa::dsp::WindowType>(c.window);
      cs.center = c.center != 0;
      cs.source_format = oa::AudioFormat{c.sample_rate, count};
      cpp.push_back(std::move(cs));
    }
    auto result = oa::dsp::istft_channels(cpp);
    if (!result) {
      return oa::capi::from_status(result.status());
    }
    auto* audio = new oa_audio;
    audio->buffer = std::move(*result);
    *out = audio;
    return oa::capi::make_ok();
  });
}

/* --- Griffin-Lim --- */

oa_status oa_griffin_lim(const oa_spectrogram* mag, const oa_stft_options* opt, int num_channels,
                         int iterations, unsigned seed, oa_audio** out) {
  if (!mag || !mag->data || !out) {
    return oa::capi::invalid_arg("oa_griffin_lim: null");
  }
  *out = nullptr;
  if (mag->n_frames <= 0 || mag->n_bins <= 0) {
    return oa::capi::invalid_arg("oa_griffin_lim: empty spectrogram");
  }
  OA_CAPI_TRY_STAT({
    oa::Spectrogram cpp;
    const std::size_t n = static_cast<std::size_t>(mag->n_frames) * static_cast<std::size_t>(mag->n_bins);
    cpp.data.assign(mag->data, mag->data + n);
    cpp.n_frames = mag->n_frames;
    cpp.n_bins = mag->n_bins;
    cpp.hop_length = mag->hop_length;
    cpp.n_fft = mag->n_fft;
    cpp.source_format = oa::AudioFormat{mag->sample_rate, num_channels > 0 ? num_channels : 1};

    oa::dsp::GriffinLimOptions gl;
    gl.iterations = iterations > 0 ? iterations : 32;
    gl.seed = seed;
    auto result = oa::dsp::griffin_lim(cpp, to_options(opt), gl);
    if (!result) {
      return oa::capi::from_status(result.status());
    }
    auto* audio = new oa_audio;
    audio->buffer = std::move(*result);
    *out = audio;
    return oa::capi::make_ok();
  });
}

/* --- Time-scale modification --- */

void oa_time_stretch_options_default(oa_time_stretch_options* opt) {
  if (!opt) {
    return;
  }
  opt->frame_length = 0;
  opt->hop_length = 0;
  opt->tolerance = 0;
}

static oa_audio* tsm(const oa_audio* audio, double factor, bool pitch_mode,
                     const oa_time_stretch_options* opt) {
  if (!audio) {
    return nullptr;
  }
  oa::dsp::TimeStretchOptions topt;
  if (opt) {
    topt.frame_length = opt->frame_length;
    topt.hop_length = opt->hop_length;
    topt.tolerance = opt->tolerance;
  }
  OA_CAPI_TRY_HANDLE({
    if (pitch_mode) {
      return wrap_buffer(oa::dsp::pitch_shift(audio->buffer, factor, topt));
    }
    return wrap_buffer(oa::dsp::time_stretch(audio->buffer, factor, topt));
  });
}

oa_audio* oa_time_stretch(const oa_audio* audio, double rate, const oa_time_stretch_options* opt) {
  return tsm(audio, rate, false, opt);
}

oa_audio* oa_pitch_shift(const oa_audio* audio, double semitones,
                         const oa_time_stretch_options* opt) {
  return tsm(audio, semitones, true, opt);
}

}  // extern "C"
