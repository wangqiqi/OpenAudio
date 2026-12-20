// sherpa-onnx transducer ASR path (see sherpa.hpp). Reference semantics
// mirror the upstream sherpa-onnx v2.0 offline transducer recognizer on
// kaldi-native-fbank v1.23: the fbank front end reproduces knf's frame
// extraction (reflected edges for snip_edges=false), window processing
// (DC removal, pre-emphasis that also scales sample 0, povey window over
// frame_length-1) and HTK mel filterbank (open-interval triangles,
// num_bins+1 mel delta, log floored at FLT_EPSILON). All model files are
// external bundle assets (Apache-2.0 for the pinned zipformer-small).

#include "sherpa.hpp"

#include <oa/core/log.hpp>
#include <oa/dsp/mono.hpp>
#include <oa/dsp/resample.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <limits>

namespace oa {
namespace asr {
namespace {

constexpr int kSampleRate = 16000;
constexpr int kFeatDim = 80;
constexpr int kFrameShift = 160;    // 10 ms
constexpr int kFrameLength = 400;   // 25 ms
constexpr int kFftLength = 512;     // round_to_power_of_two(400)
constexpr int kNumBins = kFftLength / 2 + 1;  // 257 power bins
constexpr int kMelLowFreq = 20;     // knf/sherpa defaults
constexpr int kMelHighFreq = 7600;  // high_freq = -400 -> nyquist - 400
constexpr float kPreemphCoeff = 0.97f;
constexpr std::int64_t kBlankId = 0;  // <blk> in zipformer tokens.txt
constexpr int kMaxTokensPerFrame = 16;  // greedy loop runaway guard

std::string trim_ws(const std::string& s) {
  const auto is_ws = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
  std::size_t b = 0, e = s.size();
  while (b < e && is_ws(s[b])) ++b;
  while (e > b && is_ws(s[e - 1])) --e;
  return s.substr(b, e - b);
}

// Mono float samples at 16 kHz (same preparation as the moonshine path).
std::vector<float> prepare_waveform(const AudioBuffer& audio) {
  AudioBuffer prepared;
  if (audio.sample_rate() != kSampleRate) {
    auto rs = dsp::resample(audio, kSampleRate);
    if (!rs.ok()) {
      return {};
    }
    prepared = std::move(rs.value());
  } else {
    prepared = audio.clone();
  }
  if (prepared.num_channels() > 1) {
    return dsp::mix_to_mono(prepared);
  }
  return std::vector<float>(prepared.data(), prepared.data() + prepared.num_samples());
}

// ─────────────────────────────────────────────────────────────────────────────
// Radix-2 in-place FFT (n a power of two; the fbank only ever calls it with
// kFftLength). Split re/im arrays, decimation-in-time.
// ─────────────────────────────────────────────────────────────────────────────

void fftInPlace(std::vector<float>& re, std::vector<float>& im, int n) {
  // Bit-reversal permutation.
  for (int i = 1, j = 0; i < n; ++i) {
    int bit = n >> 1;
    for (; j & bit; bit >>= 1) {
      j ^= bit;
    }
    j ^= bit;
    if (i < j) {
      std::swap(re[i], re[j]);
      std::swap(im[i], im[j]);
    }
  }
  for (int len = 2; len <= n; len <<= 1) {
    const double ang = -2.0 * 3.14159265358979323846 / len;
    const double wr = std::cos(ang);
    const double wi = std::sin(ang);
    for (int i = 0; i < n; i += len) {
      double cr = 1.0;
      double ci = 0.0;
      for (int k = 0; k < len / 2; ++k) {
        const float ur = re[i + k];
        const float ui = im[i + k];
        const float vr = static_cast<float>(re[i + k + len / 2] * cr - im[i + k + len / 2] * ci);
        const float vi = static_cast<float>(re[i + k + len / 2] * ci + im[i + k + len / 2] * cr);
        re[i + k] = ur + vr;
        im[i + k] = ui + vi;
        re[i + k + len / 2] = ur - vr;
        im[i + k + len / 2] = ui - vi;
        const double nr = cr * wr - ci * wi;
        ci = cr * wi + ci * wr;
        cr = nr;
      }
    }
  }
}

// ─────────────────────────────────────────────────────────────────────────────
// kaldi-native-fbank v1.23 fbank front end
// ─────────────────────────────────────────────────────────────────────────────

// HTK mel scale (knf MelScale / InverseMelScale).
float hzToMel(float f) {
  return 1127.0f * std::log(1.0f + f / 700.0f);
}

float melToHz(float m) {
  return 700.0f * (std::exp(m / 1127.0f) - 1.0f);
}

/// Sparse kaldi mel filterbank, [num_bins][kNumBins-power-bin grid). knf
/// builds it over the first PaddedWindowSize()/2 = 256 FFT bins at
/// sample_freq/512 Hz spacing, with strictly-interior triangles
/// (mel > left && mel < right) spaced by (mel_high - mel_low)/(bins + 1).
struct KaldiMelFilterbank {
  std::vector<int> offset;
  std::vector<std::vector<float>> weights;
};

KaldiMelFilterbank make_kaldi_mel_filterbank() {
  const float bin_width = static_cast<float>(kSampleRate) / kFftLength;
  const int num_fft_bins = kFftLength / 2;  // 256: the nyquist bin never joins
  const float mel_low = hzToMel(static_cast<float>(kMelLowFreq));
  const float mel_high = hzToMel(static_cast<float>(kMelHighFreq));
  const float mel_delta = (mel_high - mel_low) / (kFeatDim + 1);

  KaldiMelFilterbank fb;
  fb.offset.resize(kFeatDim, 0);
  fb.weights.resize(kFeatDim);
  for (int b = 0; b < kFeatDim; ++b) {
    const float left = mel_low + b * mel_delta;
    const float center = mel_low + (b + 1) * mel_delta;
    const float right = mel_low + (b + 2) * mel_delta;
    int first = -1;
    int last = -1;
    std::vector<float> row(static_cast<std::size_t>(num_fft_bins), 0.0f);
    for (int i = 0; i < num_fft_bins; ++i) {
      const float mel = hzToMel(bin_width * i);
      if (mel > left && mel < right) {
        row[static_cast<std::size_t>(i)] =
            (mel <= center) ? (mel - left) / (center - left)
                            : (right - mel) / (right - center);
        if (first == -1) first = i;
        last = i;
      }
    }
    if (first == -1) {
      // knf tolerates an empty triangle with an all-zero filter (only bin 0
      // is silent about it); keep the same behaviour.
      fb.offset[static_cast<std::size_t>(b)] = 0;
      fb.weights[static_cast<std::size_t>(b)] = {};
      continue;
    }
    fb.offset[static_cast<std::size_t>(b)] = first;
    fb.weights[static_cast<std::size_t>(b)].assign(
        row.begin() + first, row.begin() + last + 1);
  }
  return fb;
}

/// One frame of 400 samples → 80 log-fbank values (knf ProcessWindow order:
/// DC removal, pre-emphasis, povey window; then rfft + power + mel + log).
void fbank_frame(const float* frame, const std::vector<float>& povey,
                 const KaldiMelFilterbank& mel, std::vector<float>& out_80) {
  // RemoveDcOffset.
  float mean = 0.0f;
  for (int i = 0; i < kFrameLength; ++i) mean += frame[i];
  mean /= kFrameLength;
  std::vector<float> w(frame, frame + kFrameLength);
  for (auto& v : w) v -= mean;

  // Preemphasize (knf variant: sample 0 is scaled too: d[0] -= c*d[0]).
  for (int i = kFrameLength - 1; i > 0; --i) {
    w[static_cast<std::size_t>(i)] -= kPreemphCoeff * w[static_cast<std::size_t>(i - 1)];
  }
  w[0] -= kPreemphCoeff * w[0];

  // Povey window: (0.5 - 0.5*cos(2*pi*i/(N-1)))^0.85 — Hann-like with zeros
  // at the edges; knf keeps the N-1 denominator for povey (only "hann" gets
  // the periodic N denominator).
  for (int i = 0; i < kFrameLength; ++i) {
    w[static_cast<std::size_t>(i)] *= povey[static_cast<std::size_t>(i)];
  }

  // Zero-pad to kFftLength, rfft, kaldi power spectrum (bin 0 and the
  // nyquist bin are real: power = re^2; interior bins re^2 + im^2).
  std::vector<float> re(static_cast<std::size_t>(kFftLength), 0.0f);
  std::vector<float> im(static_cast<std::size_t>(kFftLength), 0.0f);
  std::copy(w.begin(), w.end(), re.begin());
  fftInPlace(re, im, kFftLength);
  std::vector<float> power(static_cast<std::size_t>(kNumBins));
  power[0] = re[0] * re[0];
  power[static_cast<std::size_t>(kNumBins - 1)] =
      re[static_cast<std::size_t>(kFftLength / 2)] *
      re[static_cast<std::size_t>(kFftLength / 2)];
  for (int i = 1; i < kFftLength / 2; ++i) {
    power[static_cast<std::size_t>(i)] =
        re[static_cast<std::size_t>(i)] * re[static_cast<std::size_t>(i)] +
        im[static_cast<std::size_t>(i)] * im[static_cast<std::size_t>(i)];
  }

  // Mel filterbank + log (kaldi hard floor at FLT_EPSILON).
  for (int b = 0; b < kFeatDim; ++b) {
    float energy = 0.0f;
    const auto& weights = mel.weights[static_cast<std::size_t>(b)];
    const int off = mel.offset[static_cast<std::size_t>(b)];
    for (std::size_t k = 0; k < weights.size(); ++k) {
      energy += weights[k] * power[static_cast<std::size_t>(off) + k];
    }
    out_80[static_cast<std::size_t>(b)] =
        std::log(std::max(energy, std::numeric_limits<float>::epsilon()));
  }
}

/// knf frame extraction with snip_edges=false: frame t is centered on
/// shift*t + shift/2, samples outside the waveform are reflected
/// (-s-1 / 2*dim-1-s, repeatedly until inside).
StatusOr<dnn::Tensor> compute_fbank(const std::vector<float>& wave) {
  if (wave.empty()) {
    return Status::error(StatusCode::InvalidArg, "sherpa: empty waveform");
  }
  const int num_frames = static_cast<int>((static_cast<std::int64_t>(wave.size()) +
                                           kFrameShift / 2) / kFrameShift);
  if (num_frames <= 0) {
    return Status::error(StatusCode::InvalidArg, "sherpa: waveform shorter than one frame");
  }

  std::vector<float> povey(static_cast<std::size_t>(kFrameLength));
  for (int i = 0; i < kFrameLength; ++i) {
    const double t = 3.14159265358979323846 * 2.0 * i / (kFrameLength - 1);
    povey[static_cast<std::size_t>(i)] =
        static_cast<float>(std::pow(0.5 - 0.5 * std::cos(t), 0.85));
  }
  const KaldiMelFilterbank mel = make_kaldi_mel_filterbank();

  dnn::Tensor tensor;
  tensor.type = dnn::DataType::Float32;
  tensor.shape = {1, num_frames, kFeatDim};
  tensor.data.assign(static_cast<std::size_t>(num_frames) * kFeatDim, 0.0f);

  std::vector<float> frame(static_cast<std::size_t>(kFrameLength));
  std::vector<float> features(kFeatDim);
  for (int t = 0; t < num_frames; ++t) {
    const std::int64_t start = kFrameShift * t + kFrameShift / 2 - kFrameLength / 2;
    for (int i = 0; i < kFrameLength; ++i) {
      std::int64_t s = start + i;
      while (s < 0 || s >= static_cast<std::int64_t>(wave.size())) {
        s = (s < 0) ? -s - 1
                    : 2 * static_cast<std::int64_t>(wave.size()) - 1 - s;
      }
      frame[static_cast<std::size_t>(i)] = wave[static_cast<std::size_t>(s)];
    }
    fbank_frame(frame.data(), povey, mel, features);
    std::copy(features.begin(), features.end(),
              tensor.data.begin() + static_cast<std::ptrdiff_t>(t) * kFeatDim);
  }
  return tensor;
}

// ─────────────────────────────────────────────────────────────────────────────
// Transducer greedy decode (sherpa-onnx OfflineRecognizer greedy search)
// ─────────────────────────────────────────────────────────────────────────────

StatusOr<std::vector<std::int64_t>> greedy_search(dnn::Session& decoder,
                                                  dnn::Session& joiner,
                                                  const dnn::Tensor& encoder_out,
                                                  std::int64_t num_frames,
                                                  std::size_t hidden_dim) {
  // Initial prediction-network context: two blanks (zipformer consumes the
  // last 2 emitted tokens, not the standard RNN-T single token).
  std::vector<std::int64_t> context = {kBlankId, kBlankId};
  std::vector<std::int64_t> emitted;

  for (std::int64_t t = 0; t < num_frames; ++t) {
    const float* enc_frame =
        encoder_out.data.data() + static_cast<std::size_t>(t) * hidden_dim;
    // A frame can emit several tokens: loop until the joint network says
    // blank (the emission updates the decoder context in place).
    for (int emissions = 0; emissions < kMaxTokensPerFrame; ++emissions) {
      dnn::Tensor y;
      y.type = dnn::DataType::Int64;
      y.shape = {1, 2};
      y.i64_data = {context[0], context[1]};

      dnn::Tensor enc;
      enc.type = dnn::DataType::Float32;
      enc.shape = {1, static_cast<std::int64_t>(hidden_dim)};
      enc.data.assign(enc_frame, enc_frame + hidden_dim);

      auto dec_out = decoder.run({y});
      if (!dec_out.ok()) {
        return Status::error(StatusCode::BackendError,
                             "sherpa: decoder run failed: " + dec_out.status().message());
      }
      if (dec_out->empty() || dec_out->at(0).data.empty()) {
        return Status::error(StatusCode::BackendError, "sherpa: decoder returned no output");
      }

      auto logits = joiner.run({enc, dec_out->at(0)});
      if (!logits.ok()) {
        return Status::error(StatusCode::BackendError,
                             "sherpa: joiner run failed: " + logits.status().message());
      }
      const auto& logit = logits->at(0);
      if (logit.data.empty()) {
        return Status::error(StatusCode::BackendError, "sherpa: joiner returned no output");
      }

      const std::size_t vocab = logit.data.size();
      int best = 0;
      float best_val = -std::numeric_limits<float>::max();
      for (std::size_t i = 0; i < vocab; ++i) {
        if (logit.data[i] > best_val) {
          best_val = logit.data[i];
          best = static_cast<int>(i);
        }
      }

      if (best == static_cast<int>(kBlankId)) {
        break;
      }
      emitted.push_back(best);
      context = {context[1], best};
    }
  }
  return emitted;
}

// Character-proportioned word timing inside [start, end] (same spreading rule
// as the whisper/moonshine paths — the transducer carries no word timing).
void append_proportioned_words(Segment& seg, std::vector<Word>& all, double start,
                               double end) {
  if (seg.text.empty()) {
    return;
  }
  std::vector<std::string> words;
  std::size_t i = 0;
  while (i < seg.text.size()) {
    while (i < seg.text.size() && seg.text[i] == ' ') ++i;
    std::size_t b = i;
    while (i < seg.text.size() && seg.text[i] != ' ') ++i;
    if (i > b) {
      words.push_back(seg.text.substr(b, i - b));
    }
  }
  if (words.empty()) {
    return;
  }
  std::size_t total_chars = 0;
  for (const std::string& w : words) {
    total_chars += w.size();
  }
  const double span = end - start;
  double acc = 0.0;
  for (std::size_t w = 0; w < words.size(); ++w) {
    Word out_w;
    out_w.text = words[w];
    out_w.start =
        start + span * (static_cast<double>(acc) / static_cast<double>(total_chars));
    acc += words[w].size();
    out_w.end = (w + 1 == words.size())
                    ? end
                    : start + span * (static_cast<double>(acc) /
                                      static_cast<double>(total_chars));
    seg.words.push_back(out_w);
    all.push_back(out_w);
  }
}

}  // namespace

Status SherpaTokenizer::load(const std::string& path) {
  std::ifstream ifs(path);
  if (!ifs) {
    return Status::error(StatusCode::IoError, "sherpa: cannot open tokens file: " + path);
  }
  std::string line;
  int next_id = 0;
  while (std::getline(ifs, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    // "<symbol> <id>": symbols never contain spaces (word pieces use the ▁
    // marker), so split at the last whitespace run.
    std::size_t end = line.find_last_not_of(" \t");
    if (end == std::string::npos) {
      continue;  // blank line
    }
    std::size_t sep = line.find_last_of(" \t", end);
    if (sep == std::string::npos || sep == 0) {
      return Status::error(StatusCode::IoError,
                           "sherpa: malformed tokens line in " + path + ": " + line);
    }
    const std::string id_str = trim_ws(line.substr(sep + 1));
    int id = -1;
    if (std::sscanf(id_str.c_str(), "%d", &id) != 1 || id < 0) {
      return Status::error(StatusCode::IoError,
                           "sherpa: bad token id '" + id_str + "' in " + path);
    }
    if (id != next_id) {
      return Status::error(StatusCode::IoError,
                           "sherpa: non-contiguous token ids in " + path +
                               " (expected " + std::to_string(next_id) + ", got " +
                               std::to_string(id) + ")");
    }
    tokens_.push_back(line.substr(0, sep));
    ++next_id;
  }
  if (tokens_.empty()) {
    return Status::error(StatusCode::IoError, "sherpa: empty tokens file: " + path);
  }
  return Status::OK();
}

std::string SherpaTokenizer::decode(const std::vector<std::int64_t>& ids) const {
  std::string out;
  for (std::int64_t id : ids) {
    if (id < 0 || static_cast<std::size_t>(id) >= tokens_.size()) {
      continue;
    }
    out += tokens_[static_cast<std::size_t>(id)];
  }
  // The BPE space marker "▁" (U+2581, 0xE2 0x96 0x81) becomes a plain space.
  std::string clean;
  for (std::size_t i = 0; i < out.size(); ++i) {
    if (i + 2 < out.size() && static_cast<std::uint8_t>(out[i]) == 0xE2 &&
        static_cast<std::uint8_t>(out[i + 1]) == 0x96 &&
        static_cast<std::uint8_t>(out[i + 2]) == 0x81) {
      clean += ' ';
      i += 2;
    } else {
      clean += out[i];
    }
  }
  return trim_ws(clean);
}

StatusOr<Transcript> sherpa_transcribe(dnn::Session& encoder, dnn::Session& decoder,
                                       dnn::Session& joiner,
                                       const SherpaTokenizer& tokenizer,
                                       const AudioBuffer& audio) {
  const std::vector<float> wave = prepare_waveform(audio);
  if (wave.empty()) {
    return Status::error(StatusCode::InvalidArg, "sherpa: empty or unresamplable audio");
  }
  const double total_seconds =
      static_cast<double>(audio.num_frames()) / static_cast<double>(audio.sample_rate());

  auto features = compute_fbank(wave);
  if (!features.ok()) {
    return features.status();
  }

  dnn::Tensor x_lens;
  x_lens.type = dnn::DataType::Int64;
  x_lens.shape = {1};
  x_lens.i64_data = {features->shape[1]};

  auto enc_out = encoder.run({features.value(), x_lens});
  if (!enc_out.ok()) {
    return Status::error(StatusCode::BackendError,
                         "sherpa: encoder run failed: " + enc_out.status().message());
  }
  if (enc_out->size() < 2 || enc_out->at(0).data.empty() || enc_out->at(0).shape.size() < 3) {
    return Status::error(StatusCode::BackendError,
                         "sherpa: encoder returned no hidden states");
  }
  const dnn::Tensor& hidden = enc_out->at(0);
  const std::size_t hidden_dim = static_cast<std::size_t>(hidden.shape[2]);
  const std::int64_t out_frames = enc_out->at(1).i64_data.empty()
                                      ? hidden.shape[1]
                                      : enc_out->at(1).i64_data[0];
  if (out_frames > hidden.shape[1] || out_frames <= 0) {
    return Status::error(StatusCode::BackendError, "sherpa: bad encoder_out_lens");
  }

  auto emitted = greedy_search(decoder, joiner, hidden, out_frames, hidden_dim);
  if (!emitted.ok()) {
    return emitted.status();
  }

  const std::string text = tokenizer.decode(emitted.value());
  Transcript result;
  Segment seg;
  seg.start = 0.0;
  seg.end = total_seconds;
  seg.text = text;
  append_proportioned_words(seg, result.words, seg.start, seg.end);
  result.text = text;
  result.segments.push_back(std::move(seg));
  return result;
}

}  // namespace asr
}  // namespace oa
