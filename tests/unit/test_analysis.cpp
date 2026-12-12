#include <oa/analysis/analysis.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>

static int g_failures = 0;
#define CHECK(cond)                                                                          \
  do {                                                                                       \
    if (!(cond)) {                                                                           \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #cond << std::endl;      \
      ++g_failures;                                                                          \
    }                                                                                        \
  } while (0)

int main() {
  constexpr int sr = 16000;
  oa::AudioBuffer tone(sr, oa::AudioFormat{sr, 1});
  for (int i = 0; i < tone.num_frames(); ++i) {
    tone.data()[i] = 0.4f * std::sin(2.f * 3.14159265f * 220.f * i / sr);
  }

  // Silence prefix + tone should yield speech frames
  oa::AudioBuffer mixed(sr + sr / 2, oa::AudioFormat{sr, 1});
  for (int i = 0; i < sr / 2; ++i) {
    mixed.data()[i] = 0.f;
  }
  for (int i = 0; i < sr; ++i) {
    mixed.data()[sr / 2 + i] = tone.data()[i];
  }

  oa::analysis::VadOptions vopt;
  vopt.adaptive = true;
  auto vad = oa::analysis::vadEnergy(mixed, vopt);
  CHECK(vad.ok());
  CHECK(!vad->speech.empty());
  int speech_frames = 0;
  for (bool s : vad->speech) {
    speech_frames += s ? 1 : 0;
  }
  CHECK(speech_frames > 10);

  auto segs = oa::analysis::speechSegments(*vad);
  CHECK(!segs.empty());
  CHECK(segs.front().end_sec > segs.front().start_sec);

  oa::analysis::PitchOptions popt;
  popt.fmin = 80.f;
  popt.fmax = 400.f;
  auto pitch = oa::analysis::pitchF0(tone, popt);
  CHECK(pitch.ok());

  // Median voiced F0 near 220 Hz
  std::vector<float> voiced;
  for (float f0 : pitch->f0_hz) {
    if (f0 > 0.f) {
      voiced.push_back(f0);
    }
  }
  CHECK(voiced.size() > 5);
  std::nth_element(voiced.begin(), voiced.begin() + voiced.size() / 2, voiced.end());
  const float med = voiced[voiced.size() / 2];
  CHECK(std::fabs(med - 220.f) < 15.f);

  // A shorter frame right after a longer one must not read a stale
  // autocorrelation workspace (the padded FFT buffer is shared per thread).
  oa::analysis::PitchOptions reuse;
  reuse.frame_length = 640;
  CHECK(oa::analysis::pitchF0(tone, reuse).ok());
  reuse.frame_length = 512;
  auto f0_short = oa::analysis::pitchF0(tone, reuse);
  CHECK(f0_short.ok());
  voiced.clear();
  for (float f0 : f0_short->f0_hz) {
    if (f0 > 0.f) {
      voiced.push_back(f0);
    }
  }
  CHECK(voiced.size() > 5);
  std::nth_element(voiced.begin(), voiced.begin() + voiced.size() / 2, voiced.end());
  CHECK(std::fabs(voiced[voiced.size() / 2] - 220.f) < 15.f);

  if (g_failures) {
    std::cerr << g_failures << " failure(s), median_f0=" << med << "\n";
    return 1;
  }
  std::cout << "test_analysis OK (median F0=" << med << " Hz)\n";
  return 0;
}
