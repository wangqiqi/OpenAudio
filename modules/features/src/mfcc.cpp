#include <oa/features/mfcc.hpp>

#include <oa/core/parallel.hpp>

#include <cmath>
#include <vector>

namespace oa {
namespace features {
namespace {

// Precomputed DCT-II cosine table [n_out][n_in] so the per-frame transform is
// a plain matrix-vector product instead of n_out * n_in cos() calls.
void build_dct_table(int n_in, int n_out, std::vector<float>& table) {
  constexpr double pi = 3.14159265358979323846;
  table.resize(static_cast<std::size_t>(n_out) * static_cast<std::size_t>(n_in));
  for (int k = 0; k < n_out; ++k) {
    for (int n = 0; n < n_in; ++n) {
      table[static_cast<std::size_t>(k) * n_in + n] =
          static_cast<float>(std::cos(pi / static_cast<double>(n_in) *
                                      (static_cast<double>(n) + 0.5) *
                                      static_cast<double>(k)));
    }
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

  const int n_in = mel->n_bins;
  const int n_out = opt.n_mfcc;
  std::vector<float> dct_table;
  build_dct_table(n_in, n_out, dct_table);
  const float* table = dct_table.data();
  const float* mel_data = mel->ptr();
  float* out_data = out.ptr();

  oa::parallel_for(0, out.n_frames, 16, [&](int fb, int fe) {
    static thread_local std::vector<double> acc;
    acc.resize(static_cast<std::size_t>(n_out));
    for (int t = fb; t < fe; ++t) {
      const float* in = mel_data + static_cast<std::size_t>(t) * n_in;
      for (int k = 0; k < n_out; ++k) {
        double sum = 0.0;
        const float* row = table + static_cast<std::size_t>(k) * n_in;
        for (int n = 0; n < n_in; ++n) {
          sum += static_cast<double>(in[n]) * row[n];
        }
        out_data[static_cast<std::size_t>(t) * n_out + k] = static_cast<float>(sum);
      }
    }
  });
  return out;
}

}  // namespace features
}  // namespace oa
