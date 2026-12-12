// Integration: real music through time_stretch at the sprint's extreme rates.
//
// The goldberg aria fixture (44.1 kHz stereo, 10 s) is the only real musical
// material in samples/testdata, so this is the end-to-end check that the WSOLA
// path survives polyphonic content: file I/O, stereo timing, level and timbre
// all hold at 0.25x (deep slow-down) and 3x (speed-up). The unit tests pin the
// transient mechanics on synthetic clicks; this one pins the whole pipeline on
// something a person would actually listen to.
//
// The buffer is resampled to 16 kHz before stretching: the correlation search
// costs O(output_frames * tolerance * channels), so a native 44.1 kHz 0.25x
// stretch of the full 10 s takes ~18 s and would dominate the suite. Read +
// resample still exercise the native file path, and 16 kHz mono/stereo is the
// rate the rest of the DSP tests use.
#include <oa/audiocodecs/audiocodecs.hpp>
#include <oa/dsp/dsp.hpp>

#include <cmath>
#include <cstddef>
#include <iostream>
#include <string>

#ifndef OA_TESTDATA_DIR
#define OA_TESTDATA_DIR ""
#endif

namespace {

double rms(const oa::AudioBuffer& b) {
  double sum = 0.0;
  const auto n = static_cast<std::size_t>(b.num_frames()) * b.num_channels();
  for (std::size_t i = 0; i < n; ++i) {
    sum += static_cast<double>(b.data()[i]) * b.data()[i];
  }
  return std::sqrt(sum / static_cast<double>(n));
}

// Mean spectral centroid across frames (Hz): one number for timbral balance.
// Smearing partials spreads energy across the spectrum and drags the centroid;
// a clean stretch keeps it within a whisker of the input's.
double centroid(const oa::AudioBuffer& b) {
  auto spec = oa::dsp::stft(b);
  if (!spec.ok()) {
    return -1.0;
  }
  const double bin_hz = static_cast<double>(b.sample_rate()) / spec->n_fft;
  double weighted = 0.0;
  int frames = 0;
  for (int f = 0; f < spec->n_frames; ++f) {
    double mass = 0.0;
    double momentum = 0.0;
    for (int bin = 0; bin < spec->n_bins; ++bin) {
      const double m = spec->at(f, bin);
      mass += m;
      momentum += m * bin * bin_hz;
    }
    if (mass > 1e-9) {
      weighted += momentum / mass;
      ++frames;
    }
  }
  return frames > 0 ? weighted / frames : -1.0;
}

bool all_finite(const oa::AudioBuffer& b) {
  for (std::size_t i = 0; i < b.num_samples(); ++i) {
    if (!std::isfinite(b.data()[i])) {
      return false;
    }
  }
  return true;
}

}  // namespace

int main() {
  const std::string path = std::string(OA_TESTDATA_DIR) + "/music/goldberg_aria_10s.wav";
  auto audio = oa::audiocodecs::read(path);
  if (!audio) {
    std::cerr << "read failed: " << audio.status().message() << "\n";
    return 1;
  }
  if (audio->num_channels() != 2) {
    std::cerr << "expected the stereo goldberg fixture, got " << audio->num_channels() << " ch\n";
    return 1;
  }

  auto audio16 = oa::dsp::resample(*audio, 16000);
  if (!audio16) {
    std::cerr << "resample failed: " << audio16.status().message() << "\n";
    return 1;
  }

  const double in_rms = rms(*audio16);
  const double in_centroid = centroid(*audio16);
  if (in_rms <= 0.0 || in_centroid <= 0.0) {
    std::cerr << "goldberg fixture looks silent or empty\n";
    return 1;
  }

  for (const double rate : {0.25, 3.0}) {
    auto y = oa::dsp::time_stretch(*audio16, rate);
    if (!y) {
      std::cerr << "time_stretch(" << rate << ") failed: " << y.status().message() << "\n";
      return 1;
    }
    const int want_frames = static_cast<int>(std::lround(audio16->num_frames() / rate));
    if (y->num_frames() != want_frames) {
      std::cerr << "rate " << rate << ": got " << y->num_frames() << " frames, want " << want_frames
                << "\n";
      return 1;
    }
    if (y->num_channels() != audio16->num_channels() || y->sample_rate() != audio16->sample_rate()) {
      std::cerr << "rate " << rate << ": format changed (" << y->num_channels() << " ch, "
                << y->sample_rate() << " Hz)\n";
      return 1;
    }
    if (!all_finite(*y)) {
      std::cerr << "rate " << rate << ": non-finite samples\n";
      return 1;
    }

    const double out_rms = rms(*y);
    const double out_centroid = centroid(*y);
    // Level and timbral balance survive the stretch. This fixture measures
    // ~0.97 RMS and ~0.99 centroid ratio at both rates; the loose bands still
    // catch a level collapse or gross partial smearing.
    if (out_rms < 0.80 * in_rms || out_rms > 1.25 * in_rms) {
      std::cerr << "rate " << rate << ": RMS drift x" << (out_rms / in_rms) << "\n";
      return 1;
    }
    if (out_centroid < 0.88 * in_centroid || out_centroid > 1.12 * in_centroid) {
      std::cerr << "rate " << rate << ": centroid drift x" << (out_centroid / in_centroid) << "\n";
      return 1;
    }
    std::cout << "rate " << rate << ": frames=" << y->num_frames() << " rms=x" << (out_rms / in_rms)
              << " centroid=x" << (out_centroid / in_centroid) << "\n";
  }

  std::cout << "oa_itest_wav_tsm OK\n";
  return 0;
}