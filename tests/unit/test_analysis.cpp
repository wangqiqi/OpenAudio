#include <oa/analysis/analysis.hpp>
#include <oa/audiocodecs/io.hpp>
#include <oa/dnn/dnn.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <random>
#include <string>
#include <vector>

static int g_failures = 0;
#define CHECK(cond)                                                                          \
  do {                                                                                       \
    if (!(cond)) {                                                                           \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #cond << std::endl;      \
      ++g_failures;                                                                          \
    }                                                                                        \
  } while (0)

namespace {

constexpr int sr = 16000;
constexpr float kPi = 3.14159265358979323846f;

// Deterministic uniform white noise in [-amp, amp] (RMS = amp / sqrt(3)).
std::vector<float> noise(int n, float amp, unsigned seed) {
  std::mt19937 gen(seed);
  std::uniform_real_distribution<float> dist(-amp, amp);
  std::vector<float> out(static_cast<std::size_t>(n));
  for (float& v : out) {
    v = dist(gen);
  }
  return out;
}

// Adds a vowel-like burst (harmonics of f0 with a 1/h rolloff) to y, with
// 10 ms raised-cosine edges so the burst itself carries no clicks.
void add_harmonics(std::vector<float>& y, int start, int n, float f0, float amp) {
  for (int i = 0; i < n; ++i) {
    const float t = static_cast<float>(start + i) / sr;
    float s = 0.f;
    for (int h = 1; h <= 10; ++h) {
      s += std::sin(2.f * kPi * f0 * static_cast<float>(h) * t) / static_cast<float>(h);
    }
    const float ramp = std::min(static_cast<float>(i), static_cast<float>(n - i)) / (0.01f * sr);
    const float edge = std::min(1.f, ramp);
    y[static_cast<std::size_t>(start + i)] += amp * s * 0.5f * (1.f - std::cos(kPi * edge));
  }
}

// 1 s noise, 0.5 s burst, 1 s noise.
std::vector<float> noise_floor() { return noise(2 * sr + sr / 2, 0.01f, 7u); }

oa::AudioBuffer buffer_of(const std::vector<float>& samples) {
  oa::AudioBuffer buf(static_cast<int>(samples.size()), oa::AudioFormat{sr, 1});
  for (std::size_t i = 0; i < samples.size(); ++i) {
    buf.data()[i] = samples[i];
  }
  return buf;
}

// Frame indices of the 0.5 s burst that starts at 1.0 s, for a window of
// frame_length samples stepped by 160.
constexpr int kHop = 160;
constexpr int kBurstFirst = sr / kHop;
int burst_last_frame(int frame_length) { return (sr + sr / 2 - frame_length) / kHop; }

}  // namespace

int main() {
  oa::AudioBuffer tone(sr, oa::AudioFormat{sr, 1});
  for (int i = 0; i < tone.num_frames(); ++i) {
    tone.data()[i] = 0.4f * std::sin(2.f * kPi * 220.f * i / sr);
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

  // --- Spectral VAD ---
  {
    const int n = 1 + (2 * sr + sr / 2 - 512) / 160;
    const int burst_first = kBurstFirst;
    const int burst_last = burst_last_frame(512);
    const float noise_amp = 0.01f;
    // Burst power matched to the loud-noise burst below (~14 dB over the floor).
    double harmonic_gain = 0.0;
    for (int h = 1; h <= 10; ++h) {
      harmonic_gain += 1.0 / (h * h);
    }
    const float loud_amp = 0.05f;
    const float speech_amp =
        static_cast<float>(std::sqrt(2.0 * loud_amp * loud_amp / 3.0 / harmonic_gain));

    // Steady white noise: every frame sits at the floor and is aperiodic.
    auto steady = oa::analysis::vadSpectral(buffer_of(noise(2 * sr, 0.3f, 3u)));
    CHECK(steady.ok());
    CHECK(steady->hop_length == 160 && steady->frame_length == 512);
    CHECK(steady->sample_rate == sr);
    for (std::size_t f = 0; f < steady->speech.size(); ++f) {
      CHECK(!steady->speech[f]);
      CHECK(steady->periodicity[f] < 0.5f);
    }

    auto quiet = oa::analysis::vadSpectral(buffer_of(std::vector<float>(2 * sr, 0.f)));
    CHECK(quiet.ok());
    for (bool s : quiet->speech) {
      CHECK(!s);
    }

    // Equal-energy bursts over the same floor: only the periodic one is
    // speech. A level gate alone would accept both.
    std::vector<float> y_noise = noise_floor();
    const std::vector<float> loud = noise(sr / 2, loud_amp, 5u);
    for (int i = 0; i < sr / 2; ++i) {
      y_noise[static_cast<std::size_t>(sr + i)] += loud[static_cast<std::size_t>(i)];
    }
    auto loud_noise = oa::analysis::vadSpectral(buffer_of(y_noise));
    CHECK(loud_noise.ok());
    for (bool s : loud_noise->speech) {
      CHECK(!s);
    }

    std::vector<float> y_speech = noise_floor();
    add_harmonics(y_speech, sr, sr / 2, 150.f, speech_amp);
    oa::analysis::SpectralVadOptions sopt;
    auto sv = oa::analysis::vadSpectral(buffer_of(y_speech), sopt);
    CHECK(sv.ok());
    CHECK(static_cast<int>(sv->speech.size()) == n);
    CHECK(sv->periodicity.size() == sv->speech.size());
    CHECK(sv->level_db.size() == sv->speech.size());
    for (int f = burst_first; f <= burst_last; ++f) {
      CHECK(sv->speech[static_cast<std::size_t>(f)]);
    }
    // Inside the burst (clear of its 10 ms fades) the spectrum is periodic.
    for (int f = burst_first + 3; f <= burst_last - 3; ++f) {
      CHECK(sv->periodicity[static_cast<std::size_t>(f)] > sopt.periodicity_min);
    }
    const int h = sopt.hangover_frames;
    for (int f = 0; f + h < burst_first - 2; ++f) {
      CHECK(!sv->speech[static_cast<std::size_t>(f)]);
    }
    for (int f = burst_last + h + 3; f < n; ++f) {
      CHECK(!sv->speech[static_cast<std::size_t>(f)]);
    }
    // The floor is read off the noise-only frames.
    const float noise_db = 20.f * std::log10(noise_amp / std::sqrt(3.f));
    CHECK(std::fabs(sv->noise_db - noise_db) < 1.0f);

    auto ssegs = oa::analysis::speechSegments(*sv);
    CHECK(ssegs.size() == 1);
    CHECK(std::fabs(ssegs.front().start_sec - 1.0) < 0.15);
    CHECK(std::fabs(ssegs.front().end_sec - 1.55) < 0.15);

    // Very loud but aperiodic (a burst of noise ~26 dB over the floor)
    // passes through the strong-level rule.
    std::vector<float> y_bang = noise_floor();
    const std::vector<float> very_loud = noise(sr / 2, 0.2f, 9u);
    for (int i = 0; i < sr / 2; ++i) {
      y_bang[static_cast<std::size_t>(sr + i)] += very_loud[static_cast<std::size_t>(i)];
    }
    auto bang = oa::analysis::vadSpectral(buffer_of(y_bang));
    CHECK(bang.ok());
    int bang_frames = 0;
    for (int f = burst_first; f <= burst_last; ++f) {
      bang_frames += bang->speech[static_cast<std::size_t>(f)] ? 1 : 0;
    }
    CHECK(bang_frames == burst_last - burst_first + 1);
    oa::analysis::SpectralVadOptions strict;
    strict.strong_level_db = 100.f;  // shape gate only
    auto bang_strict = oa::analysis::vadSpectral(buffer_of(y_bang), strict);
    CHECK(bang_strict.ok());
    for (bool s : bang_strict->speech) {
      CHECK(!s);
    }

    CHECK(!oa::analysis::vadSpectral(tone, oa::analysis::SpectralVadOptions{sr + 1, 160}).ok());
    oa::analysis::SpectralVadOptions bad;
    bad.noise_percentile = 1.f;
    CHECK(!oa::analysis::vadSpectral(tone, bad).ok());
    oa::analysis::SpectralVadOptions no_range;
    no_range.fmax = 50.f;  // a 320-sample lag does not fit half the 512 window
    CHECK(!oa::analysis::vadSpectral(tone, no_range).ok());
  }

  // --- Blind SNR ---
  {
    const float speech_amp = 0.1f;
    const float noise_amp = 0.01f;
    std::vector<float> y = noise_floor();
    for (float& v : y) {
      v *= noise_amp / 0.01f;
    }
    add_harmonics(y, sr, sr / 2, 150.f, speech_amp);
    auto snr = oa::analysis::estimateSnr(buffer_of(y));
    CHECK(snr.ok());
    CHECK(snr->frame_db.size() == static_cast<std::size_t>(1 + (2 * sr + sr / 2 - 400) / 160));
    // Burst power: sum over harmonics of (amp/h)^2 / 2.
    double burst_power = 0.0;
    for (int h = 1; h <= 10; ++h) {
      burst_power += 0.5 * (speech_amp / h) * (speech_amp / h);
    }
    const double burst_db = 10.0 * std::log10(burst_power);
    const double noise_db = 20.0 * std::log10(noise_amp / std::sqrt(3.0));
    CHECK(std::fabs(snr->noise_db - noise_db) < 0.5);
    CHECK(std::fabs(snr->signal_db - burst_db) < 1.0);
    CHECK(std::fabs(snr->snr_db - (burst_db - noise_db)) < 1.0);

    // A steady signal has no pauses: the estimate collapses (documented).
    auto steady = oa::analysis::estimateSnr(tone);
    CHECK(steady.ok());
    CHECK(steady->snr_db < 1.0);

    CHECK(!oa::analysis::estimateSnr(tone, oa::analysis::SnrOptions{sr + 1, 160}).ok());
    oa::analysis::SnrOptions swapped;
    swapped.noise_percentile = 0.9f;
    swapped.signal_percentile = 0.1f;
    CHECK(!oa::analysis::estimateSnr(tone, swapped).ok());
  }

  // --- Silence segmentation ---
  {
    std::vector<float> y(static_cast<std::size_t>(2 * sr), 0.f);
    add_harmonics(y, sr / 4, sr / 4, 150.f, 0.2f);        // 0.25 .. 0.50 s
    add_harmonics(y, sr + sr / 4, sr / 2, 150.f, 0.02f);  // 1.25 .. 1.75 s, -20 dB
    auto buf = buffer_of(y);

    auto all = oa::analysis::nonsilentSegments(buf);
    CHECK(all.ok());
    CHECK(all->size() == 2);
    CHECK(std::fabs((*all)[0].start_sec - 0.25) < 0.04);
    CHECK(std::fabs((*all)[0].end_sec - 0.50) < 0.04);
    CHECK(std::fabs((*all)[1].start_sec - 1.25) < 0.04);
    CHECK(std::fabs((*all)[1].end_sec - 1.75) < 0.04);

    // top_db = 10 drops the quiet burst.
    oa::analysis::SilenceOptions tight;
    tight.top_db = 10.f;
    auto loud = oa::analysis::nonsilentSegments(buf, tight);
    CHECK(loud.ok());
    CHECK(loud->size() == 1);
    CHECK(std::fabs((*loud)[0].start_sec - 0.25) < 0.04);

    CHECK(oa::analysis::nonsilentSegments(buffer_of(std::vector<float>(sr, 0.f)))->empty());
    oa::analysis::SilenceOptions bad;
    bad.top_db = -1.f;
    CHECK(!oa::analysis::nonsilentSegments(buf, bad).ok());
  }

  // --- Onsets ---
  {
    // Clicks at 0.25/0.75/1.25/1.75 s: decaying noise bursts.
    std::vector<float> y(static_cast<std::size_t>(2 * sr), 0.f);
    const std::vector<float> click = noise(sr / 20, 0.5f, 11u);
    std::vector<double> expected;
    for (int c = 0; c < 4; ++c) {
      const int start = sr / 4 + c * sr / 2;
      for (std::size_t i = 0; i < click.size(); ++i) {
        const float decay = std::exp(-6.f * static_cast<float>(i) / click.size());
        y[static_cast<std::size_t>(start) + i] += click[i] * decay;
      }
      expected.push_back(static_cast<double>(start) / sr);
    }
    auto onsets = oa::analysis::detectOnsets(buffer_of(y));
    CHECK(onsets.ok());
    CHECK(onsets->size() == expected.size());
    if (onsets->size() == expected.size()) {
      for (std::size_t i = 0; i < expected.size(); ++i) {
        // The true onset lies within the hop before the reported time.
        CHECK((*onsets)[i] >= expected[i] - 1e-6);
        CHECK((*onsets)[i] - expected[i] < 160.0 / sr + 1e-6);
      }
    }

    // A longer analysis window resolves the same clicks just as accurately.
    oa::analysis::OnsetOptions oopt;
    oopt.n_fft = 1024;
    auto fine = oa::analysis::detectOnsets(buffer_of(y), oopt);
    CHECK(fine.ok());
    CHECK(fine->size() == expected.size());
    if (fine->size() == expected.size()) {
      for (std::size_t i = 0; i < expected.size(); ++i) {
        // A long window gathers the burst over several frames, so the
        // report lags by up to one window instead of one hop.
        CHECK((*fine)[i] >= expected[i] - 1e-6);
        CHECK((*fine)[i] - expected[i] < 1024.0 / sr);
      }
    }

    // Fades in and out over 100 ms so the ends are not hard cuts to digital
    // zero (a cut is a transient in its own right).
    std::vector<float> soft(static_cast<std::size_t>(sr));
    for (int i = 0; i < sr; ++i) {
      const float ramp = std::min(static_cast<float>(i), static_cast<float>(sr - i)) / (0.1f * sr);
      soft[static_cast<std::size_t>(i)] = tone.data()[i] * std::min(1.f, ramp);
    }
    // While it is steady a tone has no spectral change: nothing may be
    // reported between its fades (its sidelobes pool into the same mel
    // bands as the partial).
    auto steady = oa::analysis::detectOnsets(buffer_of(soft));
    CHECK(steady.ok());
    for (double t : *steady) {
      CHECK(t < 0.1 || t > 0.9);
    }
    // At most the start of the sound registers; never the steady stretch.
    CHECK(steady->size() <= 1);
    oa::AudioBuffer faint = buffer_of(soft);
    faint.apply_gain(1e-3f);  // levels are relative to the map's own peak
    CHECK(oa::analysis::detectOnsets(faint)->size() == steady->size());
    CHECK(oa::analysis::detectOnsets(buffer_of(std::vector<float>(sr, 0.f)))->empty());

    // The tone cut in out of silence is a transient: one onset, reported
    // within the hop after the cut. Its 20 ms fade-out at the end of the
    // file adds none — a falling level is never an onset, even though the
    // half-windowed last frame reshapes the spectrum.
    std::vector<float> cut(static_cast<std::size_t>(sr), 0.f);
    for (int i = sr / 2; i < sr; ++i) {
      cut[static_cast<std::size_t>(i)] =
          tone.data()[i - sr / 2] * std::min(1.f, static_cast<float>(sr - i) / (0.02f * sr));
    }
    auto enter = oa::analysis::detectOnsets(buffer_of(cut));
    CHECK(enter.ok());
    CHECK(enter->size() == 1);
    CHECK(!enter->empty() && std::fabs(enter->front() - 0.5) < 160.0 / sr);

    // Faded in over 300 ms instead, no single frame step stands out above
    // the local mean plus delta: a gradual rise is not an onset.
    std::vector<float> fade_in(static_cast<std::size_t>(sr), 0.f);
    for (int i = sr / 2; i < sr; ++i) {
      fade_in[static_cast<std::size_t>(i)] =
          tone.data()[i - sr / 2] * std::min(1.f, static_cast<float>(i - sr / 2) / (0.3f * sr)) *
          std::min(1.f, static_cast<float>(sr - i) / (0.1f * sr));
    }
    CHECK(oa::analysis::detectOnsets(buffer_of(fade_in))->empty());

    CHECK(!oa::analysis::detectOnsets(tone, oa::analysis::OnsetOptions{sr + 1, 160}).ok());
    oa::analysis::OnsetOptions bad;
    bad.wait = 0;
    CHECK(!oa::analysis::detectOnsets(tone, bad).ok());
    oa::analysis::OnsetOptions no_bands;
    no_bands.n_mels = 0;
    CHECK(!oa::analysis::detectOnsets(tone, no_bands).ok());
  }

  // Parallel execution must reproduce serial output bit-for-bit.
  {
    std::vector<float> y = noise_floor();
    add_harmonics(y, sr, sr / 2, 150.f, 0.05f);
    const oa::AudioBuffer sample = buffer_of(y);
    auto vad1 = oa::analysis::vadSpectral(sample);
    auto snr1 = oa::analysis::estimateSnr(sample);
    auto seg1 = oa::analysis::nonsilentSegments(sample);
    auto on1 = oa::analysis::detectOnsets(sample);
    CHECK(oa::getNumThreads() == 1);
    oa::setNumThreads(4);
    auto vad4 = oa::analysis::vadSpectral(sample);
    auto snr4 = oa::analysis::estimateSnr(sample);
    auto seg4 = oa::analysis::nonsilentSegments(sample);
    auto on4 = oa::analysis::detectOnsets(sample);
    oa::setNumThreads(1);
    CHECK(vad4->speech == vad1->speech);
    CHECK(vad4->level_db == vad1->level_db);
    CHECK(vad4->periodicity == vad1->periodicity);
    CHECK(vad4->noise_db == vad1->noise_db);
    CHECK(snr4->frame_db == snr1->frame_db);
    CHECK(snr4->snr_db == snr1->snr_db && snr4->signal_db == snr1->signal_db);
    CHECK(!seg1->empty() && seg4->size() == seg1->size());
    for (std::size_t i = 0; i < seg1->size() && i < seg4->size(); ++i) {
      CHECK((*seg4)[i].start_sec == (*seg1)[i].start_sec);
      CHECK((*seg4)[i].end_sec == (*seg1)[i].end_sec);
    }
    CHECK(on4->size() == on1->size());
    for (std::size_t i = 0; i < on1->size() && i < on4->size(); ++i) {
      CHECK((*on4)[i] == (*on1)[i]);
    }
  }

  // --- energyValleys: pause candidates for boundary snapping (SPRINT-13) ---
  {
    // Three vowel-like bursts separated by digital silence:
    // burst [0.0,0.4), gap [0.4,0.6), burst [0.6,0.8), gap [0.8,1.0),
    // burst [1.0,1.4), gap [1.4,1.5) — three gaps, three valleys.
    std::vector<float> y(sr + sr / 2, 0.f);  // 1.5 s
    add_harmonics(y, 0, sr * 2 / 5, 150.f, 0.3f);
    add_harmonics(y, sr * 3 / 5, sr * 1 / 5, 220.f, 0.3f);
    add_harmonics(y, sr, sr * 2 / 5, 180.f, 0.3f);
    const oa::AudioBuffer buf = buffer_of(y);
    auto vad = oa::analysis::vadEnergy(buf);
    CHECK(vad.ok());
    const oa::analysis::TimeSegment full{0.0, 1.5};
    auto v = oa::analysis::energyValleys(vad.value(), full);
    CHECK(v.size() == 3);
    if (v.size() == 3) {
      // Valleys land inside the gaps (frame-quantized), in time order.
      CHECK(v[0] > 0.35 && v[0] < 0.65);
      CHECK(v[1] > 0.75 && v[1] < 1.05);
      CHECK(v[2] > 1.35 && v[2] < 1.5);
      CHECK(v[0] < v[1] && v[1] < v[2]);
    }

    // min_separation wider than the largest pairwise spacing collapses to one.
    oa::analysis::ValleyOptions wide;
    wide.min_separation_sec = 1.1;
    CHECK(oa::analysis::energyValleys(vad.value(), full, wide).size() == 1);

    // depth_ratio 0 admits nothing (no energy is below mean × 0).
    oa::analysis::ValleyOptions strict;
    strict.depth_ratio = 0.0f;
    CHECK(oa::analysis::energyValleys(vad.value(), full, strict).empty());

    // A steady tone over the queried range has no minima (its ramp edges sit
    // outside the range; phase ripple stays above the depth threshold).
    std::vector<float> ty(2 * sr, 0.f);
    add_harmonics(ty, 0, 2 * sr, 150.f, 0.3f);
    auto tvad = oa::analysis::vadEnergy(buffer_of(ty));
    CHECK(tvad.ok());
    CHECK(oa::analysis::energyValleys(tvad.value(), oa::analysis::TimeSegment{0.2, 1.8}).empty());

    // Degenerate ranges: zero length and fully out of the buffer.
    CHECK(oa::analysis::energyValleys(vad.value(), oa::analysis::TimeSegment{0.5, 0.5}).empty());
    CHECK(oa::analysis::energyValleys(vad.value(), oa::analysis::TimeSegment{10.0, 11.0}).empty());
  }

  // ── Neural VAD (silero-vad) through a fake backend — zero real model ─────
  {
    // v5-signature fake: [chunk, state, sr] -> [prob, stateN]; the prob
    // sequence drives the merge assertions below.
    class FakeSilero : public oa::dnn::InferenceBackend {
     public:
      std::string name() const override { return "fake-silero"; }
      oa::Status load(const std::string&, const oa::dnn::SessionOptions&) override {
        loaded = true;
        return oa::Status::OK();
      }
      oa::StatusOr<std::vector<oa::dnn::Tensor>> run(
          const std::vector<oa::dnn::Tensor>& inputs,
          const std::vector<std::string>&,
          const std::vector<std::string>&) override {
        if (inputs.size() != 3) {
          return oa::Status::error(oa::StatusCode::InvalidArg, "fake: expected 3 inputs");
        }
        oa::dnn::Tensor prob;
        prob.type = oa::dnn::DataType::Float32;
        prob.shape = {1, 1};
        const float p = calls < static_cast<int>(probs.size())
                            ? probs[static_cast<std::size_t>(calls)]
                            : probs.back();
        prob.data = {p};
        ++calls;
        return std::vector<oa::dnn::Tensor>{prob, inputs[1]};
      }
      void unload() override {}
      bool loaded = false;
      int calls = 0;
      std::vector<float> probs{0.1f, 0.2f, 0.9f, 0.95f, 0.85f, 0.1f, 0.05f};
    };

    auto backend = std::make_unique<FakeSilero>();
    auto* fake = backend.get();
    oa::dnn::Session session(std::move(backend));
    oa::analysis::NeuralVadOptions opt;
    opt.sample_rate = sr;
    opt.chunk_samples = 512;
    auto vad = oa::analysis::NeuralVad::adopt(std::move(session), opt);
    CHECK(vad.ok());
    if (vad.ok()) {
      oa::AudioBuffer chunk(512, oa::AudioFormat{sr, 1});
      for (int i = 0; i < 512; ++i) {
        chunk.data()[i] = 0.1f * std::sin(2.f * kPi * 440.f * i / sr);
      }
      for (std::size_t i = 0; i < fake->probs.size(); ++i) {
        auto p = vad->feed(chunk);
        CHECK(p.ok());
        if (p.ok()) {
          CHECK(std::fabs(p.value() - fake->probs[i]) < 1e-6f);
        }
      }
      CHECK(vad->chunks() == static_cast<int>(fake->probs.size()));

      // Contract errors: wrong size / stereo / wrong rate / unmanageable opts.
      oa::AudioBuffer short_chunk(511, oa::AudioFormat{sr, 1});
      CHECK(!vad->feed(short_chunk).ok());
      oa::AudioBuffer stereo(512, oa::AudioFormat{sr, 2});
      CHECK(!vad->feed(stereo).ok());
      oa::AudioBuffer wrong_rate(512, oa::AudioFormat{48000, 1});
      CHECK(!vad->feed(wrong_rate).ok());

      // Segment merging on synthetic probabilities: speech run in the middle.
      auto segs = oa::analysis::neuralSegments(fake->probs, 512, sr, /*threshold=*/0.5f,
                                               /*min_speech_chunks=*/2, /*pad_chunks=*/1);
      CHECK(segs.size() == 1);
      if (segs.size() == 1) {
        // Speech chunks are 2..4; pad 1 each side -> [1, 6) chunks; the end
        // uses segments_from_mask's frame-right-edge convention (+1 frame).
        CHECK(std::fabs(segs[0].start_sec - 1.0 * 512.0 / sr) < 1e-9);
        CHECK(std::fabs(segs[0].end_sec - 7.0 * 512.0 / sr) < 1e-9);
      }
      // A run shorter than min_speech_chunks is dropped.
      CHECK(oa::analysis::neuralSegments({0.0f, 0.9f, 0.0f}, 512, sr, 0.5f, 2, 0).empty());
    }

    // create() without a bundle fails before any backend work (no ORT needed).
    oa::analysis::NeuralVadOptions bad;
    bad.model_path = "oa_test_no_such_bundle";
    CHECK(!oa::analysis::NeuralVad::create(bad).ok());
  }

  // ── Real silero-vad bundle (MIT, external; harness sets OPENAUDIO_VAD_MODEL_DIR)
  // Speech fixture must produce detected speech; digital silence must stay
  // below the gate (frozen: max prob < 0.5, no segments).
  {
    const char* vad_dir = std::getenv("OPENAUDIO_VAD_MODEL_DIR");
    if (vad_dir && *vad_dir) {
      oa::analysis::NeuralVadOptions opt;
      opt.model_path = vad_dir;
      auto speech = oa::audiocodecs::read(std::string(OA_TESTDATA_DIR) +
                                          "/speech/sample-speech-short.wav");
      CHECK(speech.ok());
      if (speech.ok()) {
        auto r = oa::analysis::vadNeural(speech.value(), opt);
        CHECK(r.ok());
        if (r.ok()) {
          float max_prob = 0.f;
          for (float p : r->speech_prob) {
            max_prob = std::max(max_prob, p);
          }
          std::cout << "neural vad speech max_prob=" << max_prob << std::endl;
          CHECK(max_prob > 0.5f);
          CHECK(!r->segments.empty());
        }
      }
      auto silence = oa::audiocodecs::read(std::string(OA_TESTDATA_DIR) +
                                           "/synthetic/silence_16k_mono.wav");
      CHECK(silence.ok());
      if (silence.ok()) {
        auto r = oa::analysis::vadNeural(silence.value(), opt);
        CHECK(r.ok());
        if (r.ok()) {
          float max_prob = 0.f;
          for (float p : r->speech_prob) {
            max_prob = std::max(max_prob, p);
          }
          std::cout << "neural vad silence max_prob=" << max_prob << std::endl;
          CHECK(max_prob < 0.5f);
          CHECK(r->segments.empty());
        }
      }
    } else {
      std::cout << "test_analysis: OPENAUDIO_VAD_MODEL_DIR not set, skipping real-model block\n";
    }
  }

  if (g_failures) {
    std::cerr << g_failures << " failure(s), median_f0=" << med << "\n";
    return 1;
  }
  std::cout << "test_analysis OK (median F0=" << med << " Hz)\n";
  return 0;
}
