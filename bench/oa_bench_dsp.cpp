// Performance harness for the hot paths (not registered with ctest).
// Usage: oa_bench_dsp [wav]   (default: the 38.5 s speech fixture)
//
// Regeneration-friendly output: one "name  ms/op  budget" row per hot path,
// so the numbers can be diffed across builds. Run with OA_NUM_THREADS to
// pin the worker count (defaults to 1 = deterministic serial baseline).
//
// Budgets: the ceiling for each path on ANY machine, set as a generous
// multiple of the reference Release numbers on the 38.5 s fixture
// (stft 8 ms, mel 8.6 ms, mfcc ~20 ms, pitchF0 31 ms serial, resample
// 7.2 ms, istft 10.5 ms) — loose enough to absorb shared-runner noise,
// tight enough that an algorithmic slowdown (a 10x regression) trips
// every row. Rows printed with OVER are surfaced as warnings by the CI
// benchmark job; the job still passes (runner noise is not a build
// failure), this is a regression alarm, not a gate.
#include <oa/analysis/analysis.hpp>
#include <oa/audiocodecs/io.hpp>
#include <oa/core/core.hpp>
#include <oa/dsp/dsp.hpp>
#include <oa/features/features.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

#ifndef OA_TESTDATA_DIR
#define OA_TESTDATA_DIR ""
#endif

namespace {

using Clock = std::chrono::steady_clock;

template <typename F>
double time_ms(F&& f, int iters) {
  const auto t0 = Clock::now();
  for (int i = 0; i < iters; ++i) {
    f();
  }
  const auto t1 = Clock::now();
  return std::chrono::duration<double, std::milli>(t1 - t0).count() / iters;
}

// Budgets in ms for the default fixture on any machine.
struct Budget {
  const char* name;
  double ms;
};
constexpr Budget kBudgets[] = {
    {"stft", 60.0},
    {"melSpectrogram", 60.0},
    {"mfcc", 120.0},
    {"pitchF0", 200.0},
    {"resample", 50.0},
    {"apply_biquad", 120.0},
    {"istft", 70.0},
};

double budget_for(const char* name) {
  for (const Budget& b : kBudgets) {
    if (std::string(b.name) == name) {
      return b.ms;
    }
  }
  return 0.0;
}

void report(const char* name, double ms) {
  const double budget = budget_for(name);
  if (budget <= 0.0) {
    std::printf("%-14s %9.2f ms/op\n", name, ms);
    return;
  }
  if (ms > budget) {
    std::printf("%-14s %9.2f ms/op  budget %.0f  OVER\n", name, ms, budget);
  } else {
    std::printf("%-14s %9.2f ms/op  budget %.0f\n", name, ms, budget);
  }
}

}  // namespace

int main(int argc, char** argv) {
  const int threads = std::getenv("OA_NUM_THREADS") ? std::atoi(std::getenv("OA_NUM_THREADS")) : 1;
  oa::setNumThreads(threads);

  std::string path = OA_TESTDATA_DIR;
  path += "/speech/sample-speech-long.wav";
  if (argc > 1) {
    path = argv[1];
  }
  auto wav = oa::audiocodecs::read(path);
  if (!wav.ok()) {
    std::fprintf(stderr, "cannot read %s\n", path.c_str());
    return 1;
  }
  std::printf("threads=%d input frames=%d sr=%d ch=%d (%s)\n", oa::getNumThreads(),
              wav->num_frames(), wav->sample_rate(), wav->num_channels(), path.c_str());

  oa::dsp::StftOptions stft_opt;
  oa::features::MelOptions mel_opt;
  oa::features::MfccOptions mfcc_opt;
  oa::analysis::PitchOptions pitch_opt;

  report("stft", time_ms([&] { auto r = oa::dsp::stft(*wav, stft_opt); }, 5));
  report("melSpectrogram", time_ms([&] { auto r = oa::features::melSpectrogram(*wav, mel_opt); }, 5));
  report("mfcc", time_ms([&] { auto r = oa::features::mfcc(*wav, mfcc_opt); }, 5));
  report("pitchF0", time_ms([&] { auto r = oa::analysis::pitchF0(*wav, pitch_opt); }, 5));
  report("resample", time_ms([&] { auto r = oa::dsp::resample(*wav, 8000); }, 5));
  {
    const auto biquad = oa::dsp::biquad_lowpass(wav->sample_rate(), 4000.0);
    report("apply_biquad", time_ms([&] { auto r = oa::dsp::apply_biquad(*wav, *biquad); }, 5));
  }
  {
    auto spec = oa::dsp::stft_complex(*wav, stft_opt);
    report("istft", time_ms([&] { auto r = oa::dsp::istft(*spec); }, 5));
  }
  return 0;
}
