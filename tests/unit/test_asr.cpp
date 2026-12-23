#include <oa/asr/asr.hpp>
#include <oa/audiocodecs/io.hpp>
#include <oa/dnn/dnn.hpp>
#include <oa/features/mel.hpp>

#include "kaldi_fbank.h"  // module-private (modules/asr/src on the include path)

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

// Simple CHECK macro (match existing test style)
#define CHECK(expr) \
  do { \
    if (!(expr)) { \
      std::cerr << "FAIL: " #expr " at " << __FILE__ << ":" << __LINE__ << std::endl; \
      return 1; \
    } \
  } while (0)

namespace {

// ── Fake streaming-zipformer backend (TASK-275 state-machine tests) ────────
// Programmable encoder/decoder/joiner triple registered through
// dnn::registerBackend: the encoder answers window runs (T=45 → 8 frames,
// states passed through), the joiner emits a token every 11th call from a
// rotating vocabulary. Call counts expose the window scheduler; the
// call-order-dependent emission makes any chunking-dependent state machine
// drift visible as a transcript difference.
// Process-level counters shared by every fake backend instance (the dnn
// factory is a plain function, so state rides on statics the test resets).
static std::shared_ptr<int> g_fake_joiner_calls = std::make_shared<int>(0);
static std::shared_ptr<int> g_fake_encoder_runs = std::make_shared<int>(0);
static std::shared_ptr<std::vector<int>> g_fake_emitted =
    std::make_shared<std::vector<int>>();

class FakeStreamBackend : public oa::dnn::InferenceBackend {
 public:
  enum class Role { kNone, kEncoder, kDecoder, kJoiner };

  FakeStreamBackend()
      : joiner_calls_(g_fake_joiner_calls),
        encoder_runs_(g_fake_encoder_runs),
        emitted_(g_fake_emitted) {}

  std::string name() const override { return "oa_fake_stream"; }

  oa::Status load(const std::string& path, const oa::dnn::SessionOptions& /*opt*/) override {
    if (path.find("fake-encoder") != std::string::npos) {
      role_ = Role::kEncoder;
    } else if (path.find("fake-decoder") != std::string::npos) {
      role_ = Role::kDecoder;
    } else if (path.find("fake-joiner") != std::string::npos) {
      role_ = Role::kJoiner;
    } else {
      return oa::Status::error(oa::StatusCode::BackendError, "fake: unknown role: " + path);
    }
    return oa::Status::OK();
  }

  oa::StatusOr<std::vector<oa::dnn::Tensor>> run(
      const std::vector<oa::dnn::Tensor>& inputs,
      const std::vector<std::string>& /*input_names*/,
      const std::vector<std::string>& /*output_names*/) override {
    if (role_ == Role::kEncoder) {
      // x [1,45,80] + 3 state tensors (float, float, int64) must all arrive.
      if (inputs.size() != 4 || inputs[0].shape != std::vector<std::int64_t>({1, 45, 80})) {
        return oa::Status::error(oa::StatusCode::BackendError, "fake encoder: bad inputs");
      }
      ++(*encoder_runs_);
      oa::dnn::Tensor enc_out;
      enc_out.type = oa::dnn::DataType::Float32;
      enc_out.shape = {1, 8, 512};
      enc_out.data.assign(8 * 512, 0.5f);
      return std::vector<oa::dnn::Tensor>{enc_out, inputs[1], inputs[2], inputs[3]};
    }
    if (role_ == Role::kDecoder) {
      oa::dnn::Tensor dec_out;
      dec_out.type = oa::dnn::DataType::Float32;
      dec_out.shape = {1, 512};
      dec_out.data.assign(512, 1.0f);
      return std::vector<oa::dnn::Tensor>{dec_out};
    }
    // Joiner: blank (0) usually wins; every 11th call a rotating token does.
    const std::int64_t call = (*joiner_calls_)++;
    oa::dnn::Tensor logit;
    logit.type = oa::dnn::DataType::Float32;
    logit.shape = {1, 500};
    logit.data.assign(500, 0.0f);
    logit.data[0] = 6.0f;  // blank beats the (all-zero) rest
    if (call % 11 == 0) {
      const int token = 3 + static_cast<int>((call / 11) % 497);  // 3..499
      logit.data[static_cast<std::size_t>(token)] = 9.0f;
      emitted_->push_back(token);
    }
    return std::vector<oa::dnn::Tensor>{logit};
  }

  void unload() override {}

  oa::StatusOr<std::vector<oa::dnn::TensorMeta>> inputInfo() override {
    if (role_ != Role::kEncoder) {
      return oa::Status::error(oa::StatusCode::BackendError, "fake: only encoder has info");
    }
    std::vector<oa::dnn::TensorMeta> out;
    out.push_back({"x", oa::dnn::DataType::Float32, {1, 45, 80}});
    out.push_back({"cached_key_0", oa::dnn::DataType::Float32, {128, 1, 128}});
    out.push_back({"cached_conv1_0", oa::dnn::DataType::Float32, {1, 192, 15}});
    out.push_back({"processed_lens", oa::dnn::DataType::Int64, {1}});
    return out;
  }

  oa::StatusOr<std::vector<oa::dnn::TensorMeta>> outputInfo() override {
    return oa::Status::error(oa::StatusCode::BackendError, "fake: outputInfo unused");
  }

  oa::StatusOr<std::vector<std::pair<std::string, std::string>>> metadata() override {
    return std::vector<std::pair<std::string, std::string>>{
        {"T", "45"}, {"decode_chunk_len", "32"}};
  }

  std::vector<int> emitted;               // tokens this joiner instance emitted
  Role role_ = Role::kNone;

 private:
  std::shared_ptr<int> joiner_calls_;     // shared across the three sessions
  std::shared_ptr<int> encoder_runs_;
  std::shared_ptr<std::vector<int>> emitted_;
};

std::unique_ptr<oa::dnn::InferenceBackend> make_fake_stream_backend() {
  return std::unique_ptr<oa::dnn::InferenceBackend>(new FakeStreamBackend());
}

void reset_fake_stream_counters() {
  *g_fake_joiner_calls = 0;
  *g_fake_encoder_runs = 0;
  g_fake_emitted->clear();
}

// ── Fake offline-transducer backend (TASK-325 unk-leak guard) ───────────────
// Scripted joiner: the joiner's argmax follows g_fake_offline_script; once
// the script is exhausted, blank (id 0) always wins, ending each frame's
// emission loop. The encoder answers every run with a fixed [1,4,64] hidden
// matrix, so the offline greedy_search frame decision is testable without a
// real ONNX model.
static std::shared_ptr<int> g_fake_offline_calls = std::make_shared<int>(0);
static std::shared_ptr<std::vector<int>> g_fake_offline_script =
    std::make_shared<std::vector<int>>();

class FakeOfflineBackend : public oa::dnn::InferenceBackend {
 public:
  enum class Role { kNone, kEncoder, kDecoder, kJoiner };

  std::string name() const override { return "oa_fake_offline"; }

  oa::Status load(const std::string& path, const oa::dnn::SessionOptions& /*opt*/) override {
    if (path.find("fake-encoder") != std::string::npos) {
      role_ = Role::kEncoder;
    } else if (path.find("fake-decoder") != std::string::npos) {
      role_ = Role::kDecoder;
    } else if (path.find("fake-joiner") != std::string::npos) {
      role_ = Role::kJoiner;
    } else {
      return oa::Status::error(oa::StatusCode::BackendError, "fake: unknown role: " + path);
    }
    return oa::Status::OK();
  }

  oa::StatusOr<std::vector<oa::dnn::Tensor>> run(
      const std::vector<oa::dnn::Tensor>& inputs,
      const std::vector<std::string>& /*input_names*/,
      const std::vector<std::string>& /*output_names*/) override {
    if (role_ == Role::kEncoder) {
      // fbank features [1,T,80] + x_lens [1]; answer with the fixed hidden.
      if (inputs.size() != 2 || inputs[0].shape.size() != 3 ||
          inputs[0].shape[2] != 80) {
        return oa::Status::error(oa::StatusCode::BackendError, "fake encoder: bad inputs");
      }
      oa::dnn::Tensor hidden;
      hidden.type = oa::dnn::DataType::Float32;
      hidden.shape = {1, 4, 64};
      hidden.data.assign(4 * 64, 0.5f);
      oa::dnn::Tensor lens;
      lens.type = oa::dnn::DataType::Int64;
      lens.shape = {1};
      lens.i64_data = {4};
      return std::vector<oa::dnn::Tensor>{hidden, lens};
    }
    if (role_ == Role::kDecoder) {
      oa::dnn::Tensor dec_out;
      dec_out.type = oa::dnn::DataType::Float32;
      dec_out.shape = {1, 8};
      dec_out.data.assign(8, 1.0f);
      return std::vector<oa::dnn::Tensor>{dec_out};
    }
    // Joiner: 10-token vocab; blank (0) beats the all-zero rest unless the
    // script nominates a different id as this call's argmax.
    const int call = (*g_fake_offline_calls)++;
    oa::dnn::Tensor logit;
    logit.type = oa::dnn::DataType::Float32;
    logit.shape = {1, 10};
    logit.data.assign(10, 0.0f);
    logit.data[0] = 6.0f;
    if (call < static_cast<int>(g_fake_offline_script->size())) {
      const int token = (*g_fake_offline_script)[static_cast<std::size_t>(call)];
      logit.data[static_cast<std::size_t>(token)] = 9.0f;
    }
    return std::vector<oa::dnn::Tensor>{logit};
  }

  void unload() override {}

 private:
  Role role_ = Role::kNone;
};

std::unique_ptr<oa::dnn::InferenceBackend> make_fake_offline_backend() {
  return std::unique_ptr<oa::dnn::InferenceBackend>(new FakeOfflineBackend());
}

// Temp bundle dir with a sherpa-zipformer-streaming MANIFEST and the fake
// file names (empty files are enough for the fake backend's load).
std::string make_fake_stream_bundle() {
  const std::string dir = "oa_test_asr_stream_bundle";
  std::filesystem::create_directories(dir);
  {
    std::ofstream ofs(dir + "/MANIFEST");
    ofs << "schema_version = 1\nname = fake-stream\nlicense = Apache-2.0\n"
           "architecture = sherpa-zipformer-streaming\n"
           "encoder = fake-encoder.onnx\ndecoder = fake-decoder.onnx\n"
           "joiner = fake-joiner.onnx\ntokens = tokens.txt\n";
  }
  for (const char* f : {"fake-encoder.onnx", "fake-decoder.onnx", "fake-joiner.onnx",
                        "tokens.txt"}) {
    std::ofstream ofs(dir + "/" + f);
    ofs << "x";
  }
  {
    // tokens: id 0 = <blk>, 1 = <sos/eos>, 2 = <unk>, 3.. = rotating words
    std::ofstream ofs(dir + "/tokens.txt");
    ofs << "<blk> 0\n<sos/eos> 1\n<unk> 2\n";
    for (int i = 3; i < 500; ++i) {
      ofs << "w" << i << " " << i << "\n";
    }
  }
  return dir;
}

// Drive one full pass over `total_samples` of silence in `chunk_size` sample
// pieces; returns the finish() transcript.
oa::StatusOr<oa::asr::Transcript> feed_in_chunks(oa::asr::StreamingRecognizer& r,
                                                 std::size_t total_samples,
                                                 std::size_t chunk_size) {
  oa::AudioFormat fmt{16000, 1};
  std::size_t fed = 0;
  while (fed < total_samples) {
    const std::size_t n = std::min(chunk_size, total_samples - fed);
    oa::AudioBuffer chunk(n, fmt);
    r.acceptWaveform(chunk);
    fed += n;
  }
  return r.finish();
}

// Get model path from environment or skip test
std::string get_model_path() {
  const char* env = std::getenv("OPENAUDIO_ASR_MODEL_DIR");
  if (env && std::strlen(env) > 0) {
    return std::string(env);
  }
  // The moonshine suite reuses this test binary against a moonshine bundle
  // (architecture=moonshine MANIFEST routes Recognizer::create internally).
  env = std::getenv("OPENAUDIO_MOONSHINE_MODEL_DIR");
  if (env && std::strlen(env) > 0) {
    return std::string(env);
  }
  // The sherpa-offline suite likewise points at a
  // architecture=sherpa-zipformer-transducer bundle (TASK-274).
  env = std::getenv("OPENAUDIO_SHERPA_MODEL_DIR");
  if (env && std::strlen(env) > 0) {
    return std::string(env);
  }
  return "";
}

// Get test audio path
std::string get_test_audio_path() {
  return std::string(OA_TESTDATA_DIR) + "/speech/sample-speech-short.wav";
}

// ── TASK-351: HTK mel-scale interop golden — frozen references ──────────────
// The HTK scale in its two canonical float spellings: 2595·log10(1+f/700)
// (features side) and the equivalent 1127·ln(1+f/700) (kaldi side). These
// are FROZEN copies of the current conventions, transcribed independently of
// the implementations under test so that swapping either side to a Slaney
// scale (librosa / torchaudio style) moves every band edge and fails the
// guards below. The float expressions deliberately mirror the production
// ones so bin floors land bit-identically on the same libm.
float ref_htk_hz_to_mel(float hz) { return 2595.f * std::log10(1.f + hz / 700.f); }
float ref_htk_mel_to_hz(float mel) { return 700.f * (std::pow(10.f, mel / 2595.f) - 1.f); }
float ref_kaldi_hz_to_mel(float hz) { return 1127.0f * std::log(1.0f + hz / 700.0f); }

// Dense 80 x 257 replica of the features filterbank geometry (makeMelFilterbank
// over n_fft=512 @ 16 kHz, fmin=20, fmax=7600): bin mapping floor((n_fft+1)·f/sr),
// frequency-linear triangles over the clamped edge bins.
std::vector<std::vector<float>> ref_features_filterbank() {
  constexpr int n_mels = 80, n_fft = 512, sr = 16000;
  const int n_bins = n_fft / 2 + 1;
  const float mel_min = ref_htk_hz_to_mel(20.f);
  const float mel_max = ref_htk_hz_to_mel(7600.f);
  std::vector<int> bins(static_cast<std::size_t>(n_mels + 2));
  for (int i = 0; i < n_mels + 2; ++i) {
    const float m = mel_min + (mel_max - mel_min) * static_cast<float>(i) / static_cast<float>(n_mels + 1);
    const float hz = ref_htk_mel_to_hz(m);
    const int b = static_cast<int>(std::floor(static_cast<float>(n_fft + 1) * hz / static_cast<float>(sr)));
    bins[static_cast<std::size_t>(i)] = std::min(std::max(b, 0), n_bins - 1);
  }
  std::vector<std::vector<float>> rows(static_cast<std::size_t>(n_mels),
                                       std::vector<float>(static_cast<std::size_t>(n_bins), 0.f));
  for (int m = 0; m < n_mels; ++m) {
    const int left = bins[static_cast<std::size_t>(m)];
    const int center = bins[static_cast<std::size_t>(m + 1)];
    const int right = bins[static_cast<std::size_t>(m + 2)];
    std::vector<float>& row = rows[static_cast<std::size_t>(m)];
    for (int k = left; k < center; ++k) {
      if (center != left) {
        row[static_cast<std::size_t>(k)] = static_cast<float>(k - left) / static_cast<float>(center - left);
      }
    }
    for (int k = center; k < right; ++k) {
      if (right != center) {
        row[static_cast<std::size_t>(k)] = static_cast<float>(right - k) / static_cast<float>(right - center);
      }
    }
  }
  return rows;
}

// Dense 80 x 257 replica of kaldi's make_kaldi_mel_filterbank: strict-interior
// triangles (mel > left && mel < right), weights linear in the mel domain,
// bins at sample_rate/512 spacing over the first 256 FFT bins (the nyquist
// bin never participates), HTK scale.
std::vector<std::vector<float>> ref_kaldi_filterbank() {
  constexpr int feat = 80, n_fft_bins = 256, sr = 16000;
  const float bin_width = static_cast<float>(sr) / 512.f;
  const float mel_low = ref_kaldi_hz_to_mel(20.f);
  const float mel_high = ref_kaldi_hz_to_mel(7600.f);
  const float delta = (mel_high - mel_low) / (feat + 1);
  std::vector<std::vector<float>> rows(static_cast<std::size_t>(feat),
                                       std::vector<float>(257, 0.f));
  for (int b = 0; b < feat; ++b) {
    const float left = mel_low + b * delta;
    const float center = mel_low + (b + 1) * delta;
    const float right = mel_low + (b + 2) * delta;
    for (int i = 0; i < n_fft_bins; ++i) {
      const float mel = ref_kaldi_hz_to_mel(bin_width * static_cast<float>(i));
      if (mel > left && mel < right) {
        rows[static_cast<std::size_t>(b)][static_cast<std::size_t>(i)] =
            (mel <= center) ? (mel - left) / (center - left)
                            : (right - mel) / (right - center);
      }
    }
  }
  return rows;
}

}  // namespace

int main() {
  std::cout << "test_asr: starting" << std::endl;

  // ── TASK-351: HTK mel-scale interop golden — kaldi fbank vs features ──────
  // Deliberately NOT end-to-end: the kaldi front end (kaldi_fbank.h) adds
  // pre-emphasis 0.97, per-frame DC removal, a povey window, exclusion of the
  // nyquist bin, strict-interior triangle edges and a FLT_EPSILON log floor —
  // none of which exist in oa::features. What both code bases share is the
  // "mel-filterbank weighted sum + natural log over the SAME power spectrum"
  // subset, which is what this golden pins:
  //   1. scale guards — both filterbank constructions are pinned band-for-bin
  //      against the frozen HTK references above. A switch to the Slaney scale
  //      on either side moves every band edge by ≥1e-2 in weight and fails.
  //   2. application-subset equivalence — the SAME kaldi weights are summed +
  //      logged both by a mirror of fbank_frame's last step and by
  //      features::melFromSpectrogram(power=false, log_mel=true); the log
  //      bases (both natural) and the weighting must agree per value.
  //   3. a frozen summary vector (frame 0, selected bands).
  // features::fbankFromSpectrogram is the linear-Hz, no-log sibling — not the
  // same object as a mel fbank, so no cross-implementation assertion applies
  // there (see spectral.hpp).
  {
    constexpr int kSr = 16000, kNfft = 512, kBins = kNfft / 2 + 1, kMels = 80, kFrames = 3;
    // Guard tolerances: 1e-5 on filter weights absorbs float/FMA wobble but
    // sits ~1000x below any Slaney-induced weight change; 1e-3 in the log
    // domain absorbs float32-vs-double accumulation (~1e-5) while staying
    // ~25x below the smallest HTK→Slaney value shift (≥0.017, median 0.25).
    constexpr float kTolWeight = 1e-5f;
    constexpr float kTolLog = 1e-3f;

    // Fixed power spectrogram: deterministic, strictly positive, no randomness.
    oa::Spectrogram power;
    power.n_frames = kFrames;
    power.n_bins = kBins;
    power.n_fft = kNfft;
    power.hop_length = 160;
    power.source_format = oa::AudioFormat{kSr, 1};
    power.data.assign(static_cast<std::size_t>(kFrames) * static_cast<std::size_t>(kBins), 0.f);
    for (int t = 0; t < kFrames; ++t) {
      for (int k = 0; k < kBins; ++k) {
        power.at(t, k) = std::exp(-static_cast<float>(k) / 85.f) *
                             (1.f + 0.25f * std::cos(0.37f * static_cast<float>(k) +
                                                     1.3f * static_cast<float>(t))) +
                         1e-3f;
      }
    }

    // 1a. features filterbank == frozen HTK reference (dense compare).
    auto fb_feat = oa::features::makeMelFilterbank(kMels, kNfft, kSr, 20.f, 7600.f);
    CHECK(fb_feat.ok());
    const auto ref_feat = ref_features_filterbank();
    for (int m = 0; m < kMels; ++m) {
      std::vector<float> row(static_cast<std::size_t>(kBins), 0.f);
      for (int k = fb_feat->start[static_cast<std::size_t>(m)];
           k < fb_feat->stop[static_cast<std::size_t>(m)]; ++k) {
        row[static_cast<std::size_t>(k)] =
            fb_feat->weights[static_cast<std::size_t>(fb_feat->offset[static_cast<std::size_t>(m)] +
                                                      (k - fb_feat->start[static_cast<std::size_t>(m)]))];
      }
      for (int k = 0; k < kBins; ++k) {
        CHECK(std::fabs(row[static_cast<std::size_t>(k)] -
                        ref_feat[static_cast<std::size_t>(m)][static_cast<std::size_t>(k)]) <= kTolWeight);
      }
    }

    // 1b. kaldi filterbank == frozen HTK reference (strict-interior, mel-linear).
    const oa::asr::kaldi_fbank::KaldiMelFilterbank& kfb =
        oa::asr::kaldi_fbank::make_kaldi_mel_filterbank();
    const auto ref_kaldi = ref_kaldi_filterbank();
    for (int b = 0; b < kMels; ++b) {
      const std::size_t off = static_cast<std::size_t>(kfb.offset[static_cast<std::size_t>(b)]);
      const std::vector<float>& w = kfb.weights[static_cast<std::size_t>(b)];
      CHECK(off + w.size() <= static_cast<std::size_t>(kBins));
      for (int k = 0; k < kBins; ++k) {
        const float impl =
            (static_cast<std::size_t>(k) >= off && static_cast<std::size_t>(k) < off + w.size())
                ? w[static_cast<std::size_t>(k) - off]
                : 0.f;
        CHECK(std::fabs(impl - ref_kaldi[static_cast<std::size_t>(b)][static_cast<std::size_t>(k)]) <=
              kTolWeight);
      }
    }

    // 2. Application subset: same kaldi weights, two "weighted sum + log" paths.
    // 2a. Mirror of fbank_frame's last step (float32 accumulation, ln with the
    //     kaldi FLT_EPSILON floor).
    std::vector<std::vector<float>> kaldi_log(static_cast<std::size_t>(kFrames),
                                              std::vector<float>(static_cast<std::size_t>(kMels), 0.f));
    for (int t = 0; t < kFrames; ++t) {
      for (int b = 0; b < kMels; ++b) {
        float energy = 0.f;
        const std::size_t off = static_cast<std::size_t>(kfb.offset[static_cast<std::size_t>(b)]);
        const std::vector<float>& w = kfb.weights[static_cast<std::size_t>(b)];
        for (std::size_t j = 0; j < w.size(); ++j) {
          energy += w[j] * power.at(t, static_cast<int>(off + j));
        }
        kaldi_log[static_cast<std::size_t>(t)][static_cast<std::size_t>(b)] =
            std::log(std::max(energy, std::numeric_limits<float>::epsilon()));
      }
    }
    // 2b. The same weights through features::melFromSpectrogram (power=false:
    //     the input is already power; log_mel=true: natural log, 1e-10 floor).
    oa::features::MelFilterbank adapted;
    adapted.n_mels = kMels;
    adapted.n_fft = kNfft;
    adapted.sample_rate = kSr;
    for (int b = 0; b < kMels; ++b) {
      const std::size_t off = static_cast<std::size_t>(kfb.offset[static_cast<std::size_t>(b)]);
      const std::vector<float>& w = kfb.weights[static_cast<std::size_t>(b)];
      adapted.start.push_back(w.empty() ? 0 : static_cast<int>(off));
      adapted.stop.push_back(w.empty() ? 0 : static_cast<int>(off + w.size()));
      adapted.offset.push_back(static_cast<int>(adapted.weights.size()));
      adapted.weights.insert(adapted.weights.end(), w.begin(), w.end());
    }
    auto mel = oa::features::melFromSpectrogram(power, adapted, false, true);
    CHECK(mel.ok());
    for (int t = 0; t < kFrames; ++t) {
      for (int b = 0; b < kMels; ++b) {
        CHECK(std::fabs(mel->at(t, b) -
                        kaldi_log[static_cast<std::size_t>(t)][static_cast<std::size_t>(b)]) <= kTolLog);
      }
    }

    // 3. Frozen summary vector: frame 0, bands {0, 1, 7, 40, 79} of the
    //    kaldi-weighted log-fbank, printed from the implementation above
    //    (both paths agreed to the last printed digit). A scale swap shifts
    //    these by ≥0.017 (median 0.25), far outside kTolLog.
    static constexpr int kSummaryBands[5] = {0, 1, 7, 40, 79};
    static constexpr float kSummary[5] = {-0.298229f,   0.0415792689f, -0.399847806f,
                                          0.0849469304f, -0.634741247f};
    for (int i = 0; i < 5; ++i) {
      CHECK(std::fabs(kaldi_log[0][static_cast<std::size_t>(kSummaryBands[i])] - kSummary[i]) <= kTolLog);
      CHECK(std::fabs(mel->at(0, kSummaryBands[i]) - kSummary[i]) <= kTolLog);
    }

    std::cout << "test_asr: kaldi/features HTK mel interop golden OK" << std::endl;
  }

  // ── Streaming state machine (TASK-275, fake backend — runs everywhere) ───
  // Window scheduling, chunk-boundary independence, finalize idempotence and
  // reset semantics, with no real model anywhere.
  {
    CHECK(oa::dnn::registerBackend("oa_fake_stream", make_fake_stream_backend).ok());
    const std::string stream_dir = make_fake_stream_bundle();

    oa::asr::Options stream_options;
    stream_options.model_path = stream_dir;
    stream_options.backend = "oa_fake_stream";
    auto recognizer = oa::asr::StreamingRecognizer::create(stream_options);
    CHECK(recognizer.ok());
    if (!recognizer.ok()) {
      return 1;
    }

    // The upstream IsReady gate (processed + T < ready) over 106000 samples
    // → (106000+80)/160 = 663 frames → windows at 0,32,…,608 = 20 windows,
    // plus the zero-padded tail window in finish().
    const std::size_t kSamples = 106000;
    constexpr int kExpectedWindows = 21;

    reset_fake_stream_counters();
    auto r1 = feed_in_chunks(recognizer.value(), kSamples, kSamples);  // one shot
    CHECK(r1.ok());
    const std::string one_shot_text = r1.value().text;
    const int one_shot_windows = *g_fake_encoder_runs;
    CHECK(one_shot_windows == kExpectedWindows);
    CHECK(!one_shot_text.empty());

    // finish() is idempotent and does no extra inference.
    const int runs_after_finish = *g_fake_encoder_runs;
    auto again = recognizer.value().finish();
    CHECK(again.ok());
    CHECK(again.value().text == one_shot_text);
    CHECK(*g_fake_encoder_runs == runs_after_finish);
    // acceptWaveform after finish() is an error until reset().
    {
      oa::AudioBuffer sample(1600, oa::AudioFormat{16000, 1});
      CHECK(!recognizer.value().acceptWaveform(sample).ok());
    }

    // Chunk boundaries are invisible: same audio, different piece sizes.
    reset_fake_stream_counters();
    recognizer.value().reset();
    auto r2 = feed_in_chunks(recognizer.value(), kSamples, 160);  // 10 ms pieces
    CHECK(r2.ok());
    CHECK(r2.value().text == one_shot_text);
    CHECK(*g_fake_encoder_runs == one_shot_windows);

    reset_fake_stream_counters();
    recognizer.value().reset();
    auto r3 = feed_in_chunks(recognizer.value(), kSamples, 1700);  // ragged pieces
    CHECK(r3.ok());
    CHECK(r3.value().text == one_shot_text);
    CHECK(*g_fake_encoder_runs == one_shot_windows);
    CHECK(static_cast<int>(g_fake_emitted->size()) == 168 / 11 + 1);  // calls 0,11,..165

    // reset(): state fully cleared, a fresh pass reproduces the transcript.
    recognizer.value().reset();
    auto empty_partial = recognizer.value().partial();
    CHECK(empty_partial.ok());
    CHECK(empty_partial.value().text.empty());
    reset_fake_stream_counters();
    {
      oa::AudioFormat fmt{16000, 1};
      oa::AudioBuffer sample(kSamples, fmt);
      CHECK(recognizer.value().acceptWaveform(sample).ok());
      // Without finish() the tail window has not run: the partial is a
      // strict prefix of the final text.
      auto mid = recognizer.value().partial();
      CHECK(mid.ok());
      CHECK(one_shot_text.rfind(mid.value().text, 0) == 0);
      auto fin = recognizer.value().finish();
      CHECK(fin.ok());
      CHECK(fin.value().text == one_shot_text);
      CHECK(*g_fake_encoder_runs == one_shot_windows);
    }

    std::filesystem::remove_all(stream_dir);
    std::cout << "test_asr: streaming state machine OK (" << one_shot_windows
              << " windows, " << g_fake_emitted->size() << " tokens)" << std::endl;
  }

  // ── Offline transducer unk-leak guard (TASK-325, fake backend) ────────────
  // The scripted joiner places <unk> (id 2) between two real tokens. Upstream
  // sherpa-onnx treats unk like blank (offline-transducer-greedy-search-
  // decoder.cc: "if (y != 0 && y != unk_id_)"), so the offline greedy_search
  // must skip unk frames: <unk> must never reach the transcript. No real
  // model involved — the fake backend answers encoder/decoder/joiner runs.
  {
    CHECK(oa::dnn::registerBackend("oa_fake_offline", make_fake_offline_backend).ok());
    const std::string offline_dir = "oa_test_asr_offline_bundle";
    std::filesystem::create_directories(offline_dir);
    {
      std::ofstream ofs(offline_dir + "/MANIFEST");
      ofs << "schema_version = 1\nname = fake-offline\nlicense = Apache-2.0\n"
             "architecture = sherpa-zipformer-transducer\n"
             "encoder = fake-encoder.onnx\ndecoder = fake-decoder.onnx\n"
             "joiner = fake-joiner.onnx\ntokens = tokens.txt\n";
    }
    for (const char* f : {"fake-encoder.onnx", "fake-decoder.onnx", "fake-joiner.onnx"}) {
      std::ofstream ofs(offline_dir + "/" + f);
      ofs << "x";
    }
    {
      std::ofstream ofs(offline_dir + "/tokens.txt");
      ofs << "<blk> 0\n<sos/eos> 1\n<unk> 2\nw3 3\nw4 4\nw5 5\nw6 6\n";
    }

    *g_fake_offline_calls = 0;
    *g_fake_offline_script = {5, 2, 6};  // token, <unk>, token; then blank ends it

    oa::asr::Options offline_options;
    offline_options.model_path = offline_dir;
    offline_options.backend = "oa_fake_offline";
    oa::AudioBuffer wave(1600, oa::AudioFormat{16000, 1});  // 0.1 s of silence
    auto offline = oa::asr::transcribe(wave, offline_options);
    CHECK(offline.ok());
    if (!offline.ok()) {
      std::cerr << "test_asr: fake offline transcribe failed: "
                << offline.status().message() << std::endl;
      return 1;
    }
    // The unk frame is skipped: only w5 and w6 survive (pre-fix, <unk>
    // leaked into the text as "w5<unk>w6").
    CHECK(offline.value().text == "w5w6");
    CHECK(offline.value().text.find("<unk>") == std::string::npos);

    std::filesystem::remove_all(offline_dir);
    std::cout << "test_asr: offline unk guard OK" << std::endl;
  }

  // No-model branches (review-2026-12.md S-11): with no model installed the
  // load must fail as a Status — never throw or abort — in every build
  // configuration (no backend linked, ORT linked without the model files).
  {
    oa::AudioBuffer silence(1600, oa::AudioFormat{16000, 1});
    oa::asr::Options no_model;
    no_model.model_path = "/nonexistent/openaudio-asr-model";
    auto one_shot = oa::asr::transcribe(silence, no_model);
    CHECK(!one_shot.ok());
    CHECK(!one_shot.status().message().empty());
    auto create_result = oa::asr::Recognizer::create(no_model);
    CHECK(!create_result.ok());
    oa::asr::Recognizer uninitialized;
    auto uninit = uninitialized.transcribe(silence);
    CHECK(uninit.status().code() == oa::StatusCode::InvalidArg);
  }

  // ── sherpa streaming bundle (TASK-275): chunked feed → finish → truth ───
  {
    const char* stream_env = std::getenv("OPENAUDIO_SHERPA_STREAM_MODEL_DIR");
    if (stream_env && std::strlen(stream_env) > 0) {
      const std::string stream_path(stream_env);
      const std::string wav_path = stream_path + "/test_wavs/0.wav";
      auto stream_audio = oa::audiocodecs::read(wav_path);
      if (!stream_audio.ok()) {
        std::cerr << "test_asr: failed to read " << wav_path << ": "
                  << stream_audio.status().message() << std::endl;
        return 1;
      }
      const auto& clip = stream_audio.value();

      oa::asr::Options stream_options;
      stream_options.model_path = stream_path;
      auto recognizer = oa::asr::StreamingRecognizer::create(stream_options);
      if (!recognizer.ok()) {
        std::cerr << "test_asr: StreamingRecognizer::create failed: "
                  << recognizer.status().message() << std::endl;
        return 1;
      }

      const std::string expected =
          "AFTER EARLY NIGHTFALL THE YELLOW LAMPS WOULD LIGHT UP HERE AND "
          "THERE THE SQUALID QUARTER OF THE BROTHELS";

      // Chunked feed (0.1 s pieces): partials appear, finish matches truth.
      const std::size_t kChunk = 1600;
      const std::size_t total =
          static_cast<std::size_t>(clip.num_frames());
      bool saw_partial = false;
      for (std::size_t off = 0; off < total; off += kChunk) {
        const std::size_t n = std::min(kChunk, total - off);
        oa::AudioFormat fmt{clip.sample_rate(), 1};
        oa::AudioBuffer chunk(n, fmt);
        std::copy(clip.data() + off, clip.data() + off + n, chunk.data());
        auto st = recognizer.value().acceptWaveform(chunk);
        if (!st.ok()) {
          std::cerr << "test_asr: acceptWaveform failed: " << st.message() << std::endl;
          return 1;
        }
        auto p = recognizer.value().partial();
        CHECK(p.ok());
        if (!p.value().text.empty()) {
          saw_partial = true;
        }
      }
      auto final_result = recognizer.value().finish();
      if (!final_result.ok()) {
        std::cerr << "test_asr: finish failed: " << final_result.status().message()
                  << std::endl;
        return 1;
      }
      const auto& streamed = final_result.value();
      std::cout << "test_asr: streaming transcript: " << streamed.text << std::endl;
      CHECK(saw_partial);
      CHECK(streamed.text == expected);

      // Structure: one full-clip segment, monotonic words, sane coverage.
      const double stream_secs = static_cast<double>(clip.num_frames()) /
                                 static_cast<double>(clip.sample_rate());
      CHECK(streamed.segments.size() == 1);
      CHECK(!streamed.words.empty());
      CHECK(streamed.words.front().start < 2.0);
      CHECK(streamed.words.back().end > 0.5 * stream_secs);
      CHECK(streamed.words.back().end <= stream_secs + 0.05);
      for (std::size_t i = 0; i < streamed.words.size(); ++i) {
        CHECK(streamed.words[i].end >= streamed.words[i].start);
        if (i > 0) {
          CHECK(streamed.words[i].start >= streamed.words[i - 1].start);
        }
      }

      // finish() is idempotent; acceptWaveform after it errors.
      auto rerun = recognizer.value().finish();
      CHECK(rerun.ok());
      CHECK(rerun.value().text == streamed.text);
      {
        oa::AudioBuffer sample(1600, oa::AudioFormat{16000, 1});
        CHECK(!recognizer.value().acceptWaveform(sample).ok());
      }

      // reset + single-shot feed: same transcript, chunking-independent.
      recognizer.value().reset();
      auto oneshot = recognizer.value().acceptWaveform(clip);
      CHECK(oneshot.ok());
      auto oneshot_final = recognizer.value().finish();
      CHECK(oneshot_final.ok());
      CHECK(oneshot_final.value().text == streamed.text);

      std::cout << "test_asr: sherpa streaming suite OK" << std::endl;
      return 0;
    }
  }

  // Check if model is available
  std::string model_path = get_model_path();
  if (model_path.empty()) {
    // MANIFEST admission (TASK-270/271) is checked before any backend work,
    // so the fail-closed branch is deterministic even without ORT.
    {
      const std::string bad_dir = "oa_test_asr_bundle_bad";
      std::filesystem::create_directories(bad_dir);
      {
        std::ofstream ofs(bad_dir + "/MANIFEST");
        ofs << "schema_version = 1\nname = sneaky\nlicense = GPL-3.0-only\n";
      }
      oa::asr::Options bad_license;
      bad_license.model_path = bad_dir;
      auto rejected = oa::asr::Recognizer::create(bad_license);
      CHECK(!rejected.ok());
      std::cout << "reject msg: " << rejected.status().message() << std::endl;
      CHECK(rejected.status().message().find("allowlist") != std::string::npos);
      std::filesystem::remove_all(bad_dir);
    }
    // FB-3: a bundle directory with no MANIFEST is rejected fail-closed unless
    // Options::allow_legacy is set (matches analysis/tts/StreamingRecognizer).
    {
      const std::string no_manifest_dir = "oa_test_asr_bundle_no_manifest";
      std::filesystem::create_directories(no_manifest_dir);
      oa::asr::Options no_manifest;
      no_manifest.model_path = no_manifest_dir;
      auto rejected = oa::asr::Recognizer::create(no_manifest);
      CHECK(!rejected.ok());
      std::cout << "no-manifest reject msg: " << rejected.status().message() << std::endl;
      CHECK(rejected.status().message().find("MANIFEST") != std::string::npos);
      // The explicit opt-in changes the outcome: admitted past the admission
      // gate (it then fails later on the missing model files, not on MANIFEST).
      no_manifest.allow_legacy = true;
      auto admitted = oa::asr::Recognizer::create(no_manifest);
      CHECK(!admitted.ok());
      CHECK(admitted.status().message().find("MANIFEST") == std::string::npos);
      std::filesystem::remove_all(no_manifest_dir);
    }
    std::cout << "test_asr: OPENAUDIO_ASR_MODEL_DIR not set, skipping" << std::endl;
    return 0;
  }

  // ── sherpa-zipformer-transducer bundle (TASK-274) ────────────────────────
  // The MANIFEST architecture key routes Recognizer::create to the sherpa
  // path; the assertions then follow the bundle's own test_wavs ground truth
  // (LibriSpeech clip 1089-134686-0001, greedy decoding is deterministic).
  {
    const std::string manifest_path = model_path + "/MANIFEST";
    std::ifstream mf(manifest_path);
    std::string manifest_text((std::istreambuf_iterator<char>(mf)),
                              std::istreambuf_iterator<char>());
    if (manifest_text.find("sherpa-zipformer-transducer") != std::string::npos) {
      // MANIFEST-routed but a model file missing must fail with the file name.
      {
        const std::string broken_dir = "oa_test_asr_sherpa_broken";
        std::filesystem::create_directories(broken_dir);
        {
          std::ofstream ofs(broken_dir + "/MANIFEST");
          ofs << "schema_version = 1\nname = broken-sherpa\nlicense = Apache-2.0\n"
                 "architecture = sherpa-zipformer-transducer\n"
                 "encoder = missing-encoder.onnx\ndecoder = missing-decoder.onnx\n"
                 "joiner = missing-joiner.onnx\ntokens = missing-tokens.txt\n";
        }
        oa::asr::Options broken;
        broken.model_path = broken_dir;
        auto rejected = oa::asr::Recognizer::create(broken);
        CHECK(!rejected.ok());
        std::cout << "test_asr: broken sherpa bundle msg: "
                  << rejected.status().message() << std::endl;
        CHECK(rejected.status().message().find("sherpa") != std::string::npos);
        std::filesystem::remove_all(broken_dir);
      }

      const std::string wav_path = model_path + "/test_wavs/0.wav";
      auto sherpa_audio = oa::audiocodecs::read(wav_path);
      if (!sherpa_audio.ok()) {
        std::cerr << "test_asr: failed to read " << wav_path << ": "
                  << sherpa_audio.status().message() << std::endl;
        return 1;
      }

      oa::asr::Options sherpa_options;
      sherpa_options.model_path = model_path;
      auto sherpa_result = oa::asr::transcribe(sherpa_audio.value(), sherpa_options);
      if (!sherpa_result.ok()) {
        std::cerr << "test_asr: sherpa transcription failed: "
                  << sherpa_result.status().message() << std::endl;
        return 1;
      }
      const auto& sherpa = sherpa_result.value();
      std::cout << "test_asr: sherpa transcript: " << sherpa.text << std::endl;

      const std::string expected =
          "AFTER EARLY NIGHTFALL THE YELLOW LAMPS WOULD LIGHT UP HERE AND "
          "THERE THE SQUALID QUARTER OF THE BROTHELS";
      std::string sherpa_upper = sherpa.text;
      std::transform(sherpa_upper.begin(), sherpa_upper.end(),
                     sherpa_upper.begin(), ::toupper);
      if (sherpa_upper != expected) {
        std::cerr << "test_asr: sherpa transcript mismatch\n  got:      "
                  << sherpa.text << "\n  expected: " << expected << std::endl;
        return 1;
      }

      // Structure: one full-clip segment, words non-empty and monotonic.
      const double sherpa_secs =
          static_cast<double>(sherpa_audio.value().num_frames()) /
          static_cast<double>(sherpa_audio.value().sample_rate());
      CHECK(sherpa.segments.size() == 1);
      CHECK(!sherpa.words.empty());
      CHECK(sherpa.segments[0].start == 0.0);
      CHECK(sherpa.segments[0].end <= sherpa_secs + 1e-6);
      for (std::size_t i = 0; i < sherpa.words.size(); ++i) {
        CHECK(sherpa.words[i].end >= sherpa.words[i].start);
        if (i > 0) {
          CHECK(sherpa.words[i].start >= sherpa.words[i - 1].start);
        }
      }
      CHECK(sherpa.words.front().start < 2.0);
      CHECK(sherpa.words.back().end > 0.5 * sherpa_secs);

      // Reusable recognizer: deterministic across calls, identical text.
      auto sherpa_rec = oa::asr::Recognizer::create(sherpa_options);
      CHECK(sherpa_rec.ok());
      auto s1 = sherpa_rec.value().transcribe(sherpa_audio.value());
      auto s2 = sherpa_rec.value().transcribe(sherpa_audio.value());
      CHECK(s1.ok() && s2.ok());
      CHECK(s1.value().text == sherpa.text);
      CHECK(s2.value().text == sherpa.text);
      CHECK(s1.value().words.size() == sherpa.words.size());

      std::cout << "test_asr: sherpa suite OK" << std::endl;
      return 0;
    }
  }

  // Check if model files exist
  std::string encoder_path = model_path + "/encoder_model.onnx";
  std::string decoder_path = model_path + "/decoder_model.onnx";
  
  // Try to load audio
  std::string audio_path = get_test_audio_path();
  auto audio_result = oa::audiocodecs::read(audio_path);
  if (!audio_result.ok()) {
    std::cerr << "test_asr: failed to read test audio: " << audio_result.status().message() << std::endl;
    return 1;
  }
  const auto& audio = audio_result.value();

  // Run transcription
  oa::asr::Options options;
  options.model_path = model_path;
  options.language = "en";
  // whisper-tiny-timestamped predates the MANIFEST scheme; admit it explicitly
  // (FB-3) so the fail-closed default does not break the legacy real-model suite.
  options.allow_legacy = true;

  auto result = oa::asr::transcribe(audio, options);
  if (!result.ok()) {
    std::cerr << "test_asr: transcription failed: " << result.status().message() << std::endl;
    return 1;
  }

  const auto& transcript = result.value();
  std::cout << "test_asr: transcript: " << transcript.text << std::endl;

  // Basic sanity checks
  CHECK(!transcript.text.empty());

  // ── Timestamp structure (TASK-271): monotonic segments/words, sane cover ──
  const double audio_secs = static_cast<double>(audio.num_frames()) /
                            static_cast<double>(audio.sample_rate());
  CHECK(!transcript.segments.empty());
  CHECK(!transcript.words.empty());
  for (std::size_t i = 0; i < transcript.segments.size(); ++i) {
    const auto& s = transcript.segments[i];
    CHECK(s.end >= s.start);
    if (i > 0) {
      CHECK(s.start >= transcript.segments[i - 1].start);
    }
  }
  for (std::size_t i = 0; i < transcript.words.size(); ++i) {
    CHECK(transcript.words[i].end >= transcript.words[i].start);
    if (i > 0) {
      CHECK(transcript.words[i].start >= transcript.words[i - 1].start);
    }
  }
  CHECK(transcript.segments.front().start < 2.0);
  CHECK(transcript.segments.back().end <= audio_secs + 1.0);
  CHECK(transcript.segments.back().end > 0.3 * audio_secs);

  // ── Energy-valley snapping invariants (TASK-280, route B refinement) ──────
  // Snapping only nudges internal edges onto nearby frame-energy valleys:
  // words stay gapless inside a segment, the outermost edges stay anchored
  // to the segment bounds, and every edge keeps its monotone order.
  // Times are also never negative: a chained segment used to start at the
  // freshly constructed RawSegment's unbounded sentinel (end = -1) instead
  // of the boundary just consumed, silently shifting every later word ~1 s
  // early (TASK-271 follow-up) — these guards pin that fix.
  for (const auto& s : transcript.segments) {
    CHECK(s.start >= 0.0);
    CHECK(s.end >= s.start);
    for (std::size_t i = 0; i + 1 < s.words.size(); ++i) {
      CHECK(s.words[i].end == s.words[i + 1].start);
    }
    if (!s.words.empty()) {
      CHECK(s.words.front().start == s.start);
      CHECK(s.words.back().end == s.end);
      CHECK(s.words.front().end <= s.end);
    }
  }
  for (const auto& w : transcript.words) {
    CHECK(w.start >= 0.0);
    CHECK(w.end >= w.start);
  }

  // The test audio says "This sample voice recording is used for testing speech
  // recognition systems." (see samples/testdata/speech/sample-speech-transcript.txt).
  // With the pinned whisper-tiny bundle greedy decoding is deterministic, so a
  // missing keyword means the preprocessing/decode pipeline regressed — fail loudly.
  std::string lower_text = transcript.text;
  std::transform(lower_text.begin(), lower_text.end(), lower_text.begin(), ::tolower);

  bool found_keyword = lower_text.find("sample") != std::string::npos ||
                       lower_text.find("voice") != std::string::npos ||
                       lower_text.find("recording") != std::string::npos ||
                       lower_text.find("testing") != std::string::npos;

  if (!found_keyword) {
    std::cerr << "test_asr: transcript missing expected keywords: " << transcript.text << std::endl;
  }
  CHECK(found_keyword);

  // ── Recognizer: load the model once, transcribe many clips ───────────────
  // The reusable path amortizes the one-time model load across calls. Verify it
  // agrees with the one-shot result above, is deterministic across repeated
  // calls on the same recognizer, and still hits the expected keyword.
  {
    auto recognizer = oa::asr::Recognizer::create(options);
    if (!recognizer.ok()) {
      std::cerr << "test_asr: Recognizer::create failed: "
                << recognizer.status().message() << std::endl;
      return 1;
    }

    auto first = recognizer.value().transcribe(audio);
    auto second = recognizer.value().transcribe(audio);
    if (!first.ok() || !second.ok()) {
      std::cerr << "test_asr: Recognizer::transcribe failed" << std::endl;
      return 1;
    }

    std::cout << "test_asr: recognizer transcript: " << first.value().text << std::endl;

    // Repeated calls on one recognizer are deterministic, and the reusable path
    // produces exactly the one-shot transcript (same model, same clip) —
    // including the timestamp structure.
    CHECK(first.value().text == second.value().text);
    CHECK(first.value().text == transcript.text);
    CHECK(first.value().segments.size() == transcript.segments.size());
    CHECK(first.value().words.size() == transcript.words.size());

    std::string r_lower = first.value().text;
    std::transform(r_lower.begin(), r_lower.end(), r_lower.begin(), ::tolower);
    bool r_keyword = r_lower.find("sample") != std::string::npos ||
                     r_lower.find("voice") != std::string::npos ||
                     r_lower.find("recording") != std::string::npos ||
                     r_lower.find("testing") != std::string::npos;
    CHECK(r_keyword);
  }

  // ── KV-cache decoder: opt-in, byte-identical to the default path ──────────
  // The with-past decoder feeds one token at a time, reusing cached attention
  // key/values. It must produce the exact same transcript as the default
  // full-prefix decode (verified against a numpy + ORT reference during the
  // SPRINT-08 spike).
  {
    oa::asr::Options kv_options = options;
    kv_options.kv_cache = true;
    auto recognizer = oa::asr::Recognizer::create(kv_options);
    if (!recognizer.ok()) {
      std::cerr << "test_asr: KV-cache Recognizer::create failed: "
                << recognizer.status().message() << std::endl;
      return 1;
    }

    auto kv = recognizer.value().transcribe(audio);
    if (!kv.ok()) {
      std::cerr << "test_asr: KV-cache Recognizer::transcribe failed" << std::endl;
      return 1;
    }

    std::cout << "test_asr: kv-cache transcript: " << kv.value().text << std::endl;

    // The KV-cache path must be byte-identical to the default transcript.
    CHECK(kv.value().text == transcript.text);

    std::string kv_lower = kv.value().text;
    std::transform(kv_lower.begin(), kv_lower.end(), kv_lower.begin(), ::tolower);
    bool kv_keyword = kv_lower.find("sample") != std::string::npos ||
                      kv_lower.find("voice") != std::string::npos ||
                      kv_lower.find("recording") != std::string::npos ||
                      kv_lower.find("testing") != std::string::npos;
    CHECK(kv_keyword);
  }

  // ── Error paths: empty recognizer and missing model_path ─────────────────
  // Pin the documented contract: a default-constructed recognizer has no model
  // loaded and returns an error on transcribe; create() rejects an empty path.
  {
    oa::asr::Recognizer empty;
    CHECK(!empty.transcribe(audio).ok());

    oa::asr::Options bad;  // model_path left empty
    CHECK(!oa::asr::Recognizer::create(bad).ok());
  }

  std::cout << "test_asr OK" << std::endl;
  return 0;
}