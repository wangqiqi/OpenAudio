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
  std::memset(out, 0, sizeof(*out));
  auto spec = oa::dsp::stft(audio->buffer, to_options(opt));
  if (!spec.ok()) {
    return oa::capi::from_status(spec.status());
  }
  return fill_spectrogram(*spec, out);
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
}

oa_audio* oa_istft(const oa_complex_spec* spec) {
  if (!spec || !spec->re || !spec->im) {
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
  const std::size_t n =
      static_cast<std::size_t>(cpp.n_frames) * static_cast<std::size_t>(cpp.n_bins);
  cpp.re.assign(spec->re, spec->re + n);
  cpp.im.assign(spec->im, spec->im + n);

  try {
    auto audio = oa::dsp::istft(cpp);
    if (!audio.ok()) {
      return nullptr;
    }
    auto* out = new oa_audio;
    out->buffer = std::move(*audio);
    return out;
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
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
  try {
    auto stream = oa::dsp::StftStream::create(opt);
    if (!stream.ok()) {
      return nullptr;
    }
    auto* out = new oa_stft_stream;
    out->stream = std::move(*stream);
    return out;
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
}

oa_status oa_stft_stream_push(oa_stft_stream* stream, const float* mono, int n,
                              oa_spectrogram* out) {
  if (!stream || !out || (n > 0 && !mono)) {
    return oa::capi::invalid_arg("oa_stft_stream_push: null");
  }
  std::memset(out, 0, sizeof(*out));
  oa::Spectrogram frames;
  auto st = stream->stream.push(mono, n, &frames);
  if (!st.ok()) {
    return oa::capi::from_status(st);
  }
  return fill_spectrogram(frames, out);
}

oa_status oa_stft_stream_flush(oa_stft_stream* stream, oa_spectrogram* out) {
  if (!stream || !out) {
    return oa::capi::invalid_arg("oa_stft_stream_flush: null");
  }
  std::memset(out, 0, sizeof(*out));
  oa::Spectrogram frames;
  auto st = stream->stream.flush(&frames);
  if (!st.ok()) {
    return oa::capi::from_status(st);
  }
  return fill_spectrogram(frames, out);
}

void oa_stft_stream_destroy(oa_stft_stream* stream) { delete stream; }

oa_istft_stream* oa_istft_stream_create(int n_fft, int hop_length, int win_length, int window,
                                        int sample_rate) {
  try {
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
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
}

oa_status oa_istft_stream_push(oa_istft_stream* stream, const float* re, const float* im,
                               float** out_samples, int* out_count) {
  if (!stream || !re || !im || !out_samples || !out_count) {
    return oa::capi::invalid_arg("oa_istft_stream_push: null");
  }
  *out_samples = nullptr;
  *out_count = 0;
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
}

oa_status oa_istft_stream_flush(oa_istft_stream* stream, float** out_samples, int* out_count) {
  if (!stream || !out_samples || !out_count) {
    return oa::capi::invalid_arg("oa_istft_stream_flush: null");
  }
  *out_samples = nullptr;
  *out_count = 0;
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
}

void oa_istft_stream_destroy(oa_istft_stream* stream) { delete stream; }

}  // extern "C"
