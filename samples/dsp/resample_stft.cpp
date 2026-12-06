#include <oa/dsp/dsp.hpp>

#include "common/sample_utils.hpp"

#include <cmath>
#include <iostream>

int main() {
  auto buf = oa::samples::make_tone(16000, 0.5, 440.f);
  auto rs = oa::dsp::resample(buf, 8000);
  if (!rs) {
    std::cerr << rs.status().message() << "\n";
    return 1;
  }
  std::cout << "resampled -> " << rs->sample_rate() << " Hz, frames=" << rs->num_frames() << "\n";

  oa::dsp::StftOptions opt;
  opt.n_fft = 512;
  opt.hop_length = 256;
  auto spec = oa::dsp::stft(buf, opt);
  if (!spec) {
    std::cerr << spec.status().message() << "\n";
    return 1;
  }

  const int expect = static_cast<int>(std::lround(440.0 * opt.n_fft / 16000.0));
  int peak = 0;
  float best = -1.f;
  const int mid = spec->n_frames / 2;
  for (int b = 0; b < spec->n_bins; ++b) {
    if (spec->at(mid, b) > best) {
      best = spec->at(mid, b);
      peak = b;
    }
  }
  std::cout << "stft frames=" << spec->n_frames << " bins=" << spec->n_bins
            << " peak_bin=" << peak << " (expect~" << expect << ")\n";
  return 0;
}
