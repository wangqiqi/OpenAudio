#include <oa/features/mfcc.hpp>

#include <cmath>
#include <vector>

namespace oa {
namespace features {
namespace {

void dct_type2(const float* in, int n_in, float* out, int n_out) {
  constexpr double pi = 3.14159265358979323846;
  for (int k = 0; k < n_out; ++k) {
    double sum = 0.0;
    for (int n = 0; n < n_in; ++n) {
      sum += static_cast<double>(in[n]) *
             std::cos(pi / static_cast<double>(n_in) * (static_cast<double>(n) + 0.5) *
                      static_cast<double>(k));
    }
    out[k] = static_cast<float>(sum);
  }
}

}  // namespace

StatusOr<Spectrogram> mfcc(const AudioBuffer& input, const MfccOptions& opt) {
  if (opt.n_mfcc <= 0) {
    return Status::error(StatusCode::InvalidArg, "mfcc: bad n_mfcc");
  }
  MelOptions mel_opt = opt.mel;
  mel_opt.log_mel = true;
  auto mel = melSpectrogram(input, mel_opt);
  if (!mel.ok()) {
    return mel.status();
  }

  Spectrogram out;
  out.n_frames = mel->n_frames;
  out.n_bins = opt.n_mfcc;
  out.hop_length = mel->hop_length;
  out.n_fft = mel->n_fft;
  out.source_format = mel->source_format;
  out.data.assign(static_cast<std::size_t>(out.n_frames) * out.n_bins, 0.f);

  std::vector<float> frame_out(static_cast<std::size_t>(opt.n_mfcc), 0.f);
  for (int t = 0; t < mel->n_frames; ++t) {
    dct_type2(&mel->at(t, 0), mel->n_bins, frame_out.data(), opt.n_mfcc);
    for (int c = 0; c < opt.n_mfcc; ++c) {
      out.at(t, c) = frame_out[static_cast<std::size_t>(c)];
    }
  }
  return out;
}

}  // namespace features
}  // namespace oa
