#include <oa/features/features.hpp>

#include "common/sample_utils.hpp"

#include <iostream>

int main() {
  auto audio = oa::samples::make_tone(16000, 0.5, 220.f);
  oa::features::MfccOptions opt;
  opt.n_mfcc = 13;
  auto mf = oa::features::mfcc(audio, opt);
  if (!mf) {
    std::cerr << mf.status().message() << "\n";
    return 1;
  }
  const int row = mf->n_frames / 2;
  std::cout << "mfcc frames=" << mf->n_frames << " coeffs=" << mf->n_bins << " mid-frame:";
  for (int c = 0; c < mf->n_bins; ++c) {
    std::cout << " " << mf->at(row, c);
  }
  std::cout << "\n";
  return 0;
}
