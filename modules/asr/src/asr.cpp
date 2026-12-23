#include <oa/asr/asr.hpp>
#include <oa/analysis/analysis.hpp>
#include <oa/dnn/bundle.hpp>
#include <oa/dnn/dnn.hpp>
#include <oa/core/log.hpp>
#include <oa/dsp/stft.hpp>
#include <oa/dsp/resample.hpp>
#include <oa/dsp/mono.hpp>

#include "moonshine.hpp"
#include "sherpa.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <cerrno>
#include <cstdlib>
#include <limits>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace oa {
namespace asr {
namespace {

// ─────────────────────────────────────────────────────────────────────────────
// Minimal BPE tokenizer for whisper
// ─────────────────────────────────────────────────────────────────────────────

struct BPETokenizer {
  std::unordered_map<std::string, int> vocab;
  std::unordered_map<int, std::string> inv_vocab;

  bool load(const std::string& vocab_path, const std::string& merges_path) {
    {
      std::ifstream f(vocab_path);
      if (!f.is_open()) return false;
      std::string content((std::istreambuf_iterator<char>(f)),
                           std::istreambuf_iterator<char>());
      
      size_t i = 0;
      while (i < content.size()) {
        while (i < content.size() && (content[i] == ' ' || content[i] == '\n' || 
               content[i] == '\r' || content[i] == '\t' || content[i] == ',')) {
          ++i;
        }
        if (i >= content.size()) break;
        
        if (content[i] == '{' || content[i] == '}') {
          ++i;
          continue;
        }
        
        if (content[i] != '"') {
          ++i;
          continue;
        }
        size_t key_start = i + 1;
        size_t key_end = key_start;
        while (key_end < content.size() && content[key_end] != '"') {
          if (content[key_end] == '\\') key_end += 2;
          else ++key_end;
        }
        if (key_end >= content.size()) break;
        
        std::string key = content.substr(key_start, key_end - key_start);
        i = key_end + 1;
        
        while (i < content.size() && content[i] != ':') ++i;
        if (i >= content.size()) break;
        ++i;
        
        while (i < content.size() && (content[i] == ' ' || content[i] == '\t')) ++i;
        size_t val_start = i;
        while (i < content.size() && (isdigit(content[i]) || content[i] == '-')) ++i;
        
        if (i > val_start) {
          std::string val_str = content.substr(val_start, i - val_start);
          // strtol + range check: a corrupt vocab file with an out-of-int
          // token id made std::stoi throw out_of_range straight through the
          // StatusOr-facing API (review-2026-12 S-2). Negative ids skip.
          errno = 0;
          char* endp = nullptr;
          const long id_long = std::strtol(val_str.c_str(), &endp, 10);
          if (endp != val_str.c_str() + val_str.size() || errno == ERANGE ||
              id_long < 0 || id_long > std::numeric_limits<int>::max()) {
            continue;
          }
          const int id = static_cast<int>(id_long);
          vocab[key] = id;
          inv_vocab[id] = key;
        }
      }
    }
    
    (void)merges_path;
    return !vocab.empty();
  }

  std::string decode_id(int id) const {
    auto it = inv_vocab.find(id);
    return it != inv_vocab.end() ? it->second : "";
  }

  std::string decode_tokens(const std::vector<int>& ids) const {
    std::string result;
    for (int id : ids) {
      result += decode_id(id);
    }
    std::string clean;
    for (size_t i = 0; i < result.size(); ++i) {
      if (i + 1 < result.size() && 
          static_cast<unsigned char>(result[i]) == 0xC4 && 
          static_cast<unsigned char>(result[i+1]) == 0xA0) {
        clean += ' ';
        ++i;
      } else {
        clean += result[i];
      }
    }
    return clean;
  }
};

// ─────────────────────────────────────────────────────────────────────────────
// Whisper-specific constants
// ─────────────────────────────────────────────────────────────────────────────

constexpr int kSampleRate = 16000;
constexpr int kNfft = 400;
constexpr int kHopLength = 160;
constexpr int kWinLength = 400;
constexpr int kNmel = 80;
constexpr int kMaxTimeFrames = 3000;
constexpr int kMaxAudioSamples = kSampleRate * 30;
constexpr int kVocabSize = 51865;

constexpr int kStartOfTranscript = 50258;
constexpr int kEndOfText = 50257;
constexpr int kTranscribe = 50359;
constexpr int kNoTimestamps = 50363;
/// Timestamp tokens: ids [50314, 51813], each = (id - 50314) * 0.02 s.
constexpr int kTimestampBegin = 50314;
constexpr int kTimestampEnd = 51813;

bool is_timestamp_token(int id) {
  return id >= kTimestampBegin && id <= kTimestampEnd && id != kNoTimestamps;
}

double timestamp_seconds(int id) {
  return static_cast<double>(id - kTimestampBegin) * 0.02;
}

// whisper-tiny has 4 decoder layers; the with-past decoder caches one
// self-attention key/value pair per layer (plus fixed encoder cross-attention
// key/values). A different whisper size would need this adjusted.
constexpr int kDecoderLayers = 4;

std::unordered_map<std::string, int> kLanguageTokens = {
    {"en", 50259}, {"zh", 50260}, {"de", 50261}, {"es", 50262},
    {"ru", 50263}, {"ko", 50264}, {"fr", 50265}, {"ja", 50266},
    {"pt", 50267}, {"tr", 50268}, {"pl", 50269}
};

// Tokens to suppress at the beginning (from config.json begin_suppress_tokens)
std::unordered_set<int> kBeginSuppressTokens = {220, 50257};

// ─────────────────────────────────────────────────────────────────────────────
// Slaney mel filterbank (whisper / HF transformers / librosa "slaney" scale)
// ─────────────────────────────────────────────────────────────────────────────
// The in-tree features::mel uses the HTK mel scale. Whisper was trained with the
// Slaney scale plus area (enorm) normalization, so we build that filterbank here
// to keep the encoder input in-distribution.

// Moore–Glasberg / Slaney mel scale: linear below 1 kHz, logarithmic above.
double hzToMelSlaney(double f) {
  constexpr double kMinLogHz = 1000.0;
  constexpr double kMinLogMel = 15.0;
  constexpr double kLogStep = 27.0 / std::log(6.4);
  if (f < kMinLogHz) return 3.0 * f / 200.0;
  return kMinLogMel + std::log(f / kMinLogHz) * kLogStep;
}

double melToHzSlaney(double m) {
  constexpr double kMinLogHz = 1000.0;
  constexpr double kMinLogMel = 15.0;
  constexpr double kLogStep = std::log(6.4) / 27.0;
  if (m < kMinLogMel) return 200.0 * m / 3.0;
  return kMinLogHz * std::exp(kLogStep * (m - kMinLogMel));
}

/// Dense [n_mels][n_bins] Slaney mel filterbank with area (enorm) normalization.
/// Bin k sits at sample_rate * k / n_fft Hz, matching the STFT bin centers.
std::vector<float> slaneyMelFilterbank(int n_mels, int n_fft, int sample_rate,
                                       double fmin, double fmax) {
  const int n_bins = n_fft / 2 + 1;
  const double mel_min = hzToMelSlaney(fmin);
  const double mel_max = hzToMelSlaney(fmax);

  std::vector<double> filter_freqs(static_cast<std::size_t>(n_mels + 2));
  for (int i = 0; i < n_mels + 2; ++i) {
    const double mel = mel_min + (mel_max - mel_min) * i / (n_mels + 1);
    filter_freqs[static_cast<std::size_t>(i)] = melToHzSlaney(mel);
  }

  std::vector<float> fb(static_cast<std::size_t>(n_mels) * n_bins, 0.0f);
  for (int m = 0; m < n_mels; ++m) {
    const double left = filter_freqs[static_cast<std::size_t>(m)];
    const double center = filter_freqs[static_cast<std::size_t>(m + 1)];
    const double right = filter_freqs[static_cast<std::size_t>(m + 2)];
    const double enorm = 2.0 / (right - left);
    for (int k = 0; k < n_bins; ++k) {
      const double f = static_cast<double>(sample_rate) * k / n_fft;
      const double down = (f - left) / (center - left);
      const double up = (right - f) / (right - center);
      const double tri = std::max(0.0, std::min(down, up));
      fb[static_cast<std::size_t>(m) * n_bins + k] = static_cast<float>(tri * enorm);
    }
  }
  return fb;
}

// ─────────────────────────────────────────────────────────────────────────────
// Audio preprocessing
// ─────────────────────────────────────────────────────────────────────────────

StatusOr<dnn::Tensor> preprocessAudio(const AudioBuffer& audio, AudioBuffer* mono_out) {
  AudioBuffer resampled;
  if (audio.sample_rate() != kSampleRate) {
    auto rs = dsp::resample(audio, kSampleRate);
    if (!rs.ok()) return Status::error(StatusCode::InvalidArg, "asr: resample failed");
    resampled = std::move(rs.value());
  } else {
    resampled = audio.clone();
  }

  std::vector<float> mono_samples;
  if (resampled.num_channels() > 1) {
    mono_samples = dsp::mix_to_mono(resampled);
  } else {
    mono_samples.assign(resampled.data(), resampled.data() + resampled.num_samples());
  }

  // Hand the mono 16 kHz clip back to the caller when asked, so the energy-VAD
  // refinement can reuse it instead of resampling the same audio a second time
  // (S-14).
  if (mono_out != nullptr) {
    AudioFormat mono_fmt;
    mono_fmt.sample_rate = kSampleRate;
    mono_fmt.num_channels = 1;
    *mono_out = AudioBuffer(mono_samples.size(), mono_fmt);
    std::copy(mono_samples.begin(), mono_samples.end(), mono_out->data());
  }

  std::vector<float> padded(kMaxAudioSamples, 0.0f);
  int copy_len = std::min(static_cast<int>(mono_samples.size()), kMaxAudioSamples);
  std::copy(mono_samples.begin(), mono_samples.begin() + copy_len, padded.begin());

  AudioFormat fmt;
  fmt.sample_rate = kSampleRate;
  fmt.num_channels = 1;
  AudioBuffer audio_for_mel(kMaxAudioSamples, fmt);
  std::copy(padded.begin(), padded.end(), audio_for_mel.data());

  // Whisper log-mel: magnitude STFT -> Slaney mel filterbank -> log10 ->
  // dynamic-range clamp against the max -> (x + 4) / 4. This matches
  // openai-whisper / HF transformers (feature_extraction_whisper.py) so the ONNX
  // encoder sees in-distribution features. Center padding here is zero (dsp::stft);
  // whisper uses reflect, but the tail is silence and the head is a single frame,
  // so the transcript is unaffected (verified against a numpy + ORT reference).
  dsp::StftOptions stft_opt;
  stft_opt.n_fft = kNfft;
  stft_opt.hop_length = kHopLength;
  stft_opt.win_length = kWinLength;
  stft_opt.window = dsp::WindowType::Hann;
  stft_opt.center = true;
  auto spec = dsp::stft(audio_for_mel, stft_opt);
  if (!spec.ok()) {
    return Status::error(StatusCode::InvalidArg, "asr: stft failed: " + spec.status().message());
  }
  const auto& mag = spec.value();
  const int n_frames = mag.n_frames;  // 3001 for a 30 s input
  const int n_bins = mag.n_bins;      // n_fft / 2 + 1 = 201

  // Power spectrum (magnitude^2), computed once.
  std::vector<float> power(static_cast<std::size_t>(n_frames) * n_bins);
  for (int i = 0; i < n_frames * n_bins; ++i) {
    const float v = mag.data[static_cast<std::size_t>(i)];
    power[static_cast<std::size_t>(i)] = v * v;
  }

  // Slaney mel filterbank, [n_mels][n_bins].
  const std::vector<float> fb = slaneyMelFilterbank(kNmel, kNfft, kSampleRate, 0.0, 8000.0);

  // Log-mel, [n_mels][n_frames], floored at 1e-10 (log10 -> -10).
  std::vector<float> log_mel(static_cast<std::size_t>(kNmel) * n_frames, 0.0f);
  for (int t = 0; t < n_frames; ++t) {
    const float* prow = power.data() + static_cast<std::size_t>(t) * n_bins;
    for (int m = 0; m < kNmel; ++m) {
      const float* fbrow = fb.data() + static_cast<std::size_t>(m) * n_bins;
      double acc = 0.0;
      for (int k = 0; k < n_bins; ++k) {
        acc += static_cast<double>(fbrow[k]) * static_cast<double>(prow[k]);
      }
      log_mel[static_cast<std::size_t>(m) * n_frames + t] =
          static_cast<float>(std::log10(std::max(acc, 1e-10)));
    }
  }

  // Dynamic-range clamp against the max over the frames we keep, then (x+4)/4.
  // The final STFT frame is dropped (whisper emits L/hop frames, not L/hop+1).
  const int keep_frames = std::min(n_frames - 1, kMaxTimeFrames);
  float log_max = -std::numeric_limits<float>::max();
  for (int t = 0; t < keep_frames; ++t) {
    for (int m = 0; m < kNmel; ++m) {
      log_max = std::max(log_max, log_mel[static_cast<std::size_t>(m) * n_frames + t]);
    }
  }
  const float log_floor = log_max - 8.0f;

  dnn::Tensor tensor;
  tensor.type = dnn::DataType::Float32;
  tensor.shape = {1, kNmel, kMaxTimeFrames};
  tensor.data.assign(static_cast<std::size_t>(kNmel) * kMaxTimeFrames, 0.0f);
  for (int t = 0; t < keep_frames; ++t) {
    for (int m = 0; m < kNmel; ++m) {
      float v = std::max(log_mel[static_cast<std::size_t>(m) * n_frames + t], log_floor);
      v = (v + 4.0f) / 4.0f;
      tensor.data[static_cast<std::size_t>(m) * kMaxTimeFrames + t] = v;
    }
  }

  return tensor;
}

// ─────────────────────────────────────────────────────────────────────────────
// Greedy decode with token suppression
// ─────────────────────────────────────────────────────────────────────────────

/// Argmax over the final position of a decoder logits tensor `[1, seq, vocab]`.
/// `suppress_first` skips `begin_suppress_tokens` (used only on the first
/// generated step, matching HF generate's handling).
int argmaxLastToken(const dnn::Tensor& logits, bool suppress_first) {
  // Vocab dimension comes from the tensor, not the whisper-tiny constant:
  // a differently exported model with a smaller last axis used to make the
  // fixed-stride read walk past the buffer (review-2026-12 S-2).
  if (logits.shape.empty() || logits.data.empty()) {
    return -1;
  }
  const std::size_t vocab = static_cast<std::size_t>(logits.shape.back());
  if (vocab == 0 || logits.data.size() % vocab != 0) {
    return -1;  // shape/data mismatch — caller reports the decode failure
  }
  const std::size_t seq_len = logits.data.size() / vocab;
  const float* last = logits.data.data() + (seq_len - 1) * vocab;
  int best = -1;
  float best_val = -std::numeric_limits<float>::max();
  for (std::size_t i = 0; i < vocab; ++i) {
    const int idx = static_cast<int>(i);
    if (suppress_first && kBeginSuppressTokens.count(idx)) continue;
    if (last[i] > best_val) {
      best_val = last[i];
      best = idx;
    }
  }
  return best;
}

StatusOr<std::vector<int>> greedyDecode(dnn::Session& decoder,
                                         const dnn::Tensor& encoder_hidden,
                                         const std::vector<int>& prefix,
                                         int max_tokens) {
  std::vector<int> tokens = prefix;
  
  for (int step = 0; step < max_tokens; ++step) {
    // Prepare decoder input: [1, seq_len] int64
    dnn::Tensor input_ids;
    input_ids.type = dnn::DataType::Int64;
    input_ids.shape = {1, static_cast<int64_t>(tokens.size())};
    input_ids.i64_data.reserve(tokens.size());
    for (int t : tokens) {
      input_ids.i64_data.push_back(static_cast<std::int64_t>(t));
    }

    // Run decoder
    auto outputs = decoder.run({input_ids, encoder_hidden});
    
    if (!outputs.ok()) {
      return Status::error(StatusCode::BackendError, "asr: decoder run failed: " + outputs.status().message());
    }
    if (outputs->empty()) {
      return Status::error(StatusCode::BackendError, "asr: decoder returned no outputs");
    }

    const auto& logits = outputs->front();
    if (logits.data.empty()) {
      return Status::error(StatusCode::BackendError, "asr: empty logits");
    }

    // Suppress begin_suppress_tokens only at the first generated step (matches
    // HF generate's begin_suppress_tokens handling).
    int next_token = argmaxLastToken(logits, step == 0);

    if (next_token == -1) {
      return Status::error(StatusCode::BackendError, "asr: no valid token after suppression");
    }

    tokens.push_back(next_token);

    // Stop conditions
    if (next_token == kEndOfText) {
      break;
    }
  }

  return tokens;
}

/// KV-cache greedy decode: prefill the full decoder over the prefix, then feed
/// one token at a time through `decoder_past` (decoder_with_past_model.onnx),
/// reusing the cached self-attention key/values. Produces the identical token
/// sequence as `greedyDecode` (verified against a numpy + ORT reference), but
/// each cached step processes a single token instead of the whole prefix.
StatusOr<std::vector<int>> greedyDecodeKV(dnn::Session& decoder,
                                           dnn::Session& decoder_past,
                                           const dnn::Tensor& encoder_hidden,
                                           const std::vector<int>& prefix,
                                           int max_tokens) {
  // With-past model I/O names (whisper-tiny export, kDecoderLayers layers).
  // Order matches the graph: dnn::Session::run maps inputs[i] -> input_names[i].
  std::vector<std::string> input_names;
  input_names.reserve(1 + 4 * kDecoderLayers);
  input_names.push_back("input_ids");
  std::vector<std::string> output_names;
  output_names.reserve(1 + 2 * kDecoderLayers);
  output_names.push_back("logits");
  for (int l = 0; l < kDecoderLayers; ++l) {
    const std::string past = "past_key_values." + std::to_string(l);
    input_names.push_back(past + ".decoder.key");
    input_names.push_back(past + ".decoder.value");
    input_names.push_back(past + ".encoder.key");
    input_names.push_back(past + ".encoder.value");
    const std::string present = "present." + std::to_string(l);
    output_names.push_back(present + ".decoder.key");
    output_names.push_back(present + ".decoder.value");
  }

  // Prefill: full decoder over the prefix -> first logits + all present K/V.
  dnn::Tensor input_ids;
  input_ids.type = dnn::DataType::Int64;
  input_ids.shape = {1, static_cast<int64_t>(prefix.size())};
  input_ids.i64_data.reserve(prefix.size());
  for (int t : prefix) {
    input_ids.i64_data.push_back(static_cast<std::int64_t>(t));
  }

  auto prefill = decoder.run({input_ids, encoder_hidden});
  if (!prefill.ok()) {
    return Status::error(StatusCode::BackendError,
                         "asr: decoder prefill failed: " + prefill.status().message());
  }
  const auto& pre = prefill.value();
  if (pre.empty() || pre[0].data.empty()) {
    return Status::error(StatusCode::BackendError, "asr: empty logits");
  }

  std::vector<int> tokens = prefix;
  int next_token = argmaxLastToken(pre[0], /*suppress_first=*/true);
  if (next_token == -1) {
    return Status::error(StatusCode::BackendError, "asr: no valid token after suppression");
  }
  tokens.push_back(next_token);

  // Split the prefill's present.* outputs (per layer: decoder.key, decoder.value,
  // encoder.key, encoder.value) into decoder K/V (updated each step) and encoder
  // K/V (fixed — derived from encoder_hidden_states, constant across steps).
  if (pre.size() < static_cast<std::size_t>(1 + 4 * kDecoderLayers)) {
    // A differently exported decoder graph would index past its outputs.
    return Status::error(StatusCode::BackendError,
                         "asr: decoder prefill returned too few outputs for "
                         "KV split (expected 1 + 4*layers, got " +
                             std::to_string(pre.size()) + ")");
  }
  std::vector<dnn::Tensor> dec_kv(static_cast<std::size_t>(2 * kDecoderLayers));
  std::vector<dnn::Tensor> enc_kv(static_cast<std::size_t>(2 * kDecoderLayers));
  for (int l = 0; l < kDecoderLayers; ++l) {
    const std::size_t base = 1 + 4 * l;  // pre[0] is logits
    dec_kv[2 * l + 0] = pre[base + 0];
    dec_kv[2 * l + 1] = pre[base + 1];
    enc_kv[2 * l + 0] = pre[base + 2];
    enc_kv[2 * l + 1] = pre[base + 3];
  }

  if (next_token == kEndOfText) {
    return tokens;
  }

  // Cached steps: one token at a time through decoder_with_past.
  for (int step = 1; step < max_tokens; ++step) {
    dnn::Tensor last;
    last.type = dnn::DataType::Int64;
    last.shape = {1, 1};
    last.i64_data = {static_cast<std::int64_t>(tokens.back())};

    std::vector<dnn::Tensor> inputs;
    inputs.reserve(1 + 4 * kDecoderLayers);
    inputs.push_back(last);
    for (int l = 0; l < kDecoderLayers; ++l) {
      inputs.push_back(dec_kv[2 * l + 0]);
      inputs.push_back(dec_kv[2 * l + 1]);
      inputs.push_back(enc_kv[2 * l + 0]);
      inputs.push_back(enc_kv[2 * l + 1]);
    }

    auto out = decoder_past.run(inputs, input_names, output_names);
    if (!out.ok()) {
      return Status::error(StatusCode::BackendError,
                           "asr: decoder_with_past run failed: " + out.status().message());
    }
    const auto& o = out.value();
    if (o.empty() || o[0].data.empty()) {
      return Status::error(StatusCode::BackendError, "asr: empty logits");
    }

    // Update decoder K/V from the with-past present.* outputs (o[1..] are the
    // 2*kDecoderLayers decoder key/values, in layer order).
    if (o.size() < 1 + dec_kv.size()) {
      return Status::error(StatusCode::BackendError,
                           "asr: decoder_with_past returned too few outputs for "
                           "KV update (expected 1 + 2*layers, got " +
                               std::to_string(o.size()) + ")");
    }
    for (std::size_t i = 0; i < dec_kv.size(); ++i) {
      dec_kv[i] = o[1 + i];
    }

    next_token = argmaxLastToken(o[0], /*suppress_first=*/false);
    if (next_token == -1) {
      return Status::error(StatusCode::BackendError, "asr: no valid token after suppression");
    }
    tokens.push_back(next_token);

    if (next_token == kEndOfText) {
      break;
    }
  }

  return tokens;
}

// ─────────────────────────────────────────────────────────────────────────────
// Transcript assembly: timestamp tokens → segments, char-proportioned words
// ─────────────────────────────────────────────────────────────────────────────

// Energy-valley snapping radius (route B refinement, TASK-280). Same value
// and semantics as the annotator's --asr prefill (SPRINT-13): an internal
// word edge may move to the nearest frame-energy valley within this radius,
// keeping word order; the first/last edge of a segment stay anchored to the
// whisper timestamp tokens.
constexpr double kSnapRadiusSec = 0.15;

/// Move a segment's internal word edges onto nearby frame-energy valleys
/// (no ground-truth alignment: this nudges the character-proportioned
/// estimates, it does not re-align them). Word order is preserved and the
/// segment bounds stay untouched; word spans remain gapless (word i's end
/// moves together with word i+1's start).
void snap_segment_words(Segment& seg, const analysis::VadResult& vad) {
  const std::size_t n = seg.words.size();
  if (n < 2) {
    return;
  }
  auto valleys = analysis::energyValleys(
      vad, analysis::TimeSegment{seg.start, seg.end});
  if (valleys.empty()) {
    return;
  }
  std::sort(valleys.begin(), valleys.end());

  // Edge points: b[0] = segment start (anchored), b[i] = word i's start,
  // b[n] = segment end (anchored).
  std::vector<double> b(n + 1);
  b[0] = seg.start;
  for (std::size_t i = 0; i < n; ++i) {
    b[i + 1] = seg.words[i].end;
  }

  for (std::size_t i = 1; i < n; ++i) {
    double best = b[i];
    double best_d = kSnapRadiusSec;
    for (const double v : valleys) {
      const double d = std::fabs(v - b[i]);
      if (d < best_d) {
        best_d = d;
        best = v;
      }
    }
    if (best != b[i] && best > b[i - 1]) {
      b[i] = best;
    }
  }
  for (std::size_t i = 1; i <= n; ++i) {
    if (b[i] < b[i - 1]) {
      b[i] = b[i - 1];
    }
  }

  for (std::size_t i = 0; i < n; ++i) {
    seg.words[i].start = b[i];
    seg.words[i].end = b[i + 1];
  }
}

/// Build a Transcript from decoded tokens. Segment bounds come from whisper
/// timestamp tokens ((id - 50314) * 0.02 s, clamped to the clip duration);
/// when the model suppresses timestamps the whole clip is one segment. Words
/// inside a segment split by whitespace with time distributed by character
/// proportion, then nudged onto nearby frame-energy valleys when `vad` is
/// provided (route B refinement, TASK-280). `total_seconds` bounds every
/// timestamp.
Transcript build_transcript(const std::vector<int>& tokens, double total_seconds,
                            const BPETokenizer* tokenizer,
                            const analysis::VadResult* vad) {
  Transcript result;
  struct RawSegment {
    double start = 0.0;
    double end = -1.0;  // -1 = not yet bounded
    std::vector<int> token_ids;
  };
  std::vector<RawSegment> raw;
  RawSegment current;
  current.start = 0.0;

  auto clamp = [&](double t) { return std::max(0.0, std::min(t, total_seconds)); };

  for (int id : tokens) {
    if (id == kEndOfText) {
      break;
    }
    if (id == kNoTimestamps) {
      continue;  // model suppressed timestamps: keep a single full-clip segment
    }
    if (is_timestamp_token(id)) {
      // Close the current segment at this boundary and open the next. The
      // next segment starts at the boundary just consumed — reading it from
      // the freshly constructed RawSegment would pick up its `end = -1`
      // unbounded sentinel instead (TASK-271 follow-up, surfaced by the
      // TASK-280 snapping invariants).
      const double boundary = clamp(timestamp_seconds(id));
      current.end = boundary;
      raw.push_back(current);
      current = RawSegment{};
      current.start = boundary;
      continue;
    }
    if (id < kEndOfText) {
      current.token_ids.push_back(id);
    }
    // other special tokens (language/task) cannot appear after the prefix
  }
  current.end = total_seconds;
  raw.push_back(current);

  // Decode each non-empty segment's text and proportion words by characters.
  std::string full;
  std::size_t word_base = 0;  // result.words start index of the current segment
  for (const RawSegment& seg : raw) {
    if (seg.token_ids.empty() || seg.end <= seg.start) {
      continue;
    }
    Segment out;
    out.start = seg.start;
    out.end = seg.end;
    if (tokenizer != nullptr) {
      out.text = tokenizer->decode_tokens(seg.token_ids);
      const auto is_ws = [](char c) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r';
      };
      std::size_t b = 0, e = out.text.size();
      while (b < e && is_ws(out.text[b])) ++b;
      while (e > b && is_ws(out.text[e - 1])) --e;
      out.text = out.text.substr(b, e - b);
    }

    if (!out.text.empty()) {
      std::vector<std::string> words;
      std::size_t i = 0;
      while (i < out.text.size()) {
        while (i < out.text.size() && out.text[i] == ' ') ++i;
        std::size_t b = i;
        while (i < out.text.size() && out.text[i] != ' ') ++i;
        if (i > b) {
          words.push_back(out.text.substr(b, i - b));
        }
      }
      if (!words.empty()) {
        std::size_t total_chars = 0;
        for (const std::string& w : words) {
          total_chars += w.size();
        }
        const double span = out.end - out.start;
        double acc = 0.0;
        for (std::size_t w = 0; w < words.size(); ++w) {
          Word out_w;
          out_w.text = words[w];
          out_w.start = out.start + span * (static_cast<double>(acc) /
                                            static_cast<double>(total_chars));
          acc += words[w].size();
          out_w.end = (w + 1 == words.size())
                          ? out.end
                          : out.start + span * (static_cast<double>(acc) /
                                                static_cast<double>(total_chars));
          out.words.push_back(out_w);
          result.words.push_back(out_w);
        }
      }
    }

    if (vad != nullptr) {
      snap_segment_words(out, *vad);
      for (std::size_t i = 0; i < out.words.size(); ++i) {
        result.words[word_base + i] = out.words[i];
      }
    }
    word_base += out.words.size();

    if (!result.segments.empty()) {
      full += ' ';
    }
    full += out.text;
    result.segments.push_back(std::move(out));
  }
  result.text = full;
  return result;
}

}  // namespace

// ─────────────────────────────────────────────────────────────────────────────
// Recognizer: load the model once, transcribe many clips
// ─────────────────────────────────────────────────────────────────────────────

struct Recognizer::Impl {
  Options options;
  /// bundle architecture switch (MANIFEST `architecture = moonshine` routes to
  /// the moonshine path, `sherpa-zipformer-transducer` to the sherpa path;
  /// everything else stays on the whisper pipeline).
  bool moonshine = false;
  bool sherpa = false;
  dnn::Session encoder;
  dnn::Session decoder;
  /// Optional decoder_with_past_model.onnx session (loaded only when
  /// Options.kv_cache is set). When present, decode feeds one token at a time
  /// through this session, reusing cached attention key/values.
  dnn::Session decoder_past;
  bool decoder_past_ready = false;
  BPETokenizer tokenizer;
  bool tokenizer_ready = false;
  /// Moonshine path sessions/tokenizer (encoder_model.ort +
  /// decoder_model_merged.ort + tokenizer.bin).
  dnn::Session ms_encoder;
  dnn::Session ms_decoder;
  MoonshineTokenizer ms_tokenizer;
  /// sherpa-onnx transducer path sessions/tokenizer (encoder/decoder/joiner
  /// int8 ONNX + tokens.txt; filenames come from the bundle MANIFEST).
  dnn::Session sh_encoder;
  dnn::Session sh_decoder;
  dnn::Session sh_joiner;
  SherpaTokenizer sh_tokenizer;

  /// Run the full pipeline (preprocess -> encode -> greedy decode -> tokenize)
  /// on one clip, reusing the already-loaded sessions and tokenizer.
  StatusOr<Transcript> run(const AudioBuffer& audio) {
    if (sherpa) {
      return sherpa_transcribe(sh_encoder, sh_decoder, sh_joiner, sh_tokenizer, audio);
    }
    if (moonshine) {
      // vadNeural expects the bundle directory (silero_vad.onnx + MANIFEST);
      // the moonshine MANIFEST doubles as the VAD bundle manifest (MIT).
      return moonshine_transcribe(ms_encoder, ms_decoder, ms_tokenizer, audio, options.model_path);
    }
    // preprocessAudio also hands back the mono 16 kHz clip so the energy-VAD
    // refinement below reuses it instead of resampling the audio again (S-14).
    AudioBuffer mono_16k;
    auto mel_result = preprocessAudio(audio, &mono_16k);
    if (!mel_result.ok()) {
      return Status::error(StatusCode::InvalidArg, "asr: audio preprocessing failed");
    }
    const auto& mel = mel_result.value();

    auto encoder_outputs = encoder.run({mel});
    if (!encoder_outputs.ok()) {
      return Status::error(StatusCode::BackendError,
                           "asr: encoder run failed: " + encoder_outputs.status().message());
    }
    if (encoder_outputs->empty() || encoder_outputs->at(0).data.empty()) {
      return Status::error(StatusCode::BackendError, "asr: encoder returned no hidden states");
    }
    const auto& encoder_hidden = encoder_outputs->front();

    std::vector<int> prefix = {kStartOfTranscript};
    const std::string lang = options.language.empty() ? "en" : options.language;
    auto lang_it = kLanguageTokens.find(lang);
    if (lang_it != kLanguageTokens.end()) {
      prefix.push_back(lang_it->second);
    } else {
      // Silent "en" fallback made language typos unobservable (S-3);
      // behaviour is unchanged, the degradation is now visible.
      log_line(LogLevel::Warning,
               "asr: unknown language '" + lang + "' — falling back to 'en'");
      prefix.push_back(kLanguageTokens.at("en"));
    }
    prefix.push_back(kTranscribe);
    // Timestamp tokens stay enabled (no kNoTimestamps in the prefix): the
    // decode may emit timestamp boundaries, and build_transcript turns them
    // into segment/word times. The model can still emit kNoTimestamps, which
    // collapses the transcript into one full-clip segment.

    // Opt-in KV-cache path: prefill + one-token-at-a-time with-past decode.
    // Produces the identical token sequence as the default full-prefix decode.
    auto tokens_result =
        decoder_past_ready
            ? greedyDecodeKV(decoder, decoder_past, encoder_hidden, prefix, 128)
            : greedyDecode(decoder, encoder_hidden, prefix, 128);
    if (!tokens_result.ok()) {
      return Status::error(StatusCode::BackendError, "asr: decoding failed");
    }
    const auto& decoded_tokens = tokens_result.value();

    const double total_seconds = static_cast<double>(audio.num_frames()) /
                                 static_cast<double>(audio.sample_rate());

    // Route B word-edge refinement (TASK-280): snap the character-weighted
    // word edges onto nearby frame-energy valleys. A VAD/valley failure is
    // a refinement gap, not a transcription failure — the transcript stays
    // character-weighted and the degradation is visible in the log.
    std::optional<analysis::VadResult> vad;
    {
      // mono_16k was produced by preprocessAudio above (S-14) — no second
      // resample. It is already mono at 16 kHz, so vadEnergy runs on it directly.
      if (mono_16k.num_samples() > 0) {
        auto energy = analysis::vadEnergy(mono_16k);
        if (energy.ok()) {
          vad.emplace(std::move(energy.value()));
        } else {
          log_line(LogLevel::Info,
                   "asr: energy VAD failed (" + energy.status().message() +
                       ") — word edges stay character-weighted");
        }
      }
    }

    Transcript result = build_transcript(decoded_tokens, total_seconds,
                                         tokenizer_ready ? &tokenizer : nullptr,
                                         vad ? &vad.value() : nullptr);
    if (!tokenizer_ready) {
      // Tokenizer fallback: keep the old token-count placeholder, no times.
      result.segments.clear();
      result.words.clear();
      result.text = "decoded " + std::to_string(decoded_tokens.size()) + " tokens";
    }
    return result;
  }
};

Recognizer::Recognizer() = default;

Recognizer::~Recognizer() = default;

Recognizer::Recognizer(Recognizer&& other) noexcept : impl_(std::move(other.impl_)) {}

Recognizer& Recognizer::operator=(Recognizer&& other) noexcept {
  if (this != &other) {
    impl_ = std::move(other.impl_);
  }
  return *this;
}

StatusOr<Recognizer> Recognizer::create(const Options& options) {
  if (options.model_path.empty()) {
    return Status::error(StatusCode::InvalidArg, "asr: model_path is empty");
  }

  // MANIFEST admission (TASK-270/271, FB-3): fail-closed by default — a
  // bundle directory without a MANIFEST is rejected, matching the admission of
  // `analysis::NeuralVad`, `tts`, and `StreamingRecognizer`. Legacy whisper
  // bundles that predate the scheme (e.g. whisper-tiny-timestamped) may opt in
  // via `Options::allow_legacy`; the degradation is then made visible in the log.
  auto manifest = dnn::loadBundleManifest(options.model_path);
  if (manifest.ok()) {
    if (auto v = dnn::validateBundle(manifest.value()); !v.ok()) {
      return Status::error(StatusCode::InvalidArg, "asr: " + v.message());
    }
  } else if (options.allow_legacy) {
    log_line(LogLevel::Warning, "asr: no MANIFEST in " + options.model_path +
                                   " — legacy bundle admitted via allow_legacy, "
                                   "license validation skipped");
  } else {
    return Status::error(
        StatusCode::InvalidArg,
        "asr: no MANIFEST in " + options.model_path +
            " — bundle needs a MANIFEST for license admission (set "
            "Options::allow_legacy for a trusted pre-MANIFEST bundle)");
  }

  // Bundle architecture routing: `architecture = moonshine` selects the
  // moonshine path (raw-waveform encoder + merged cache-branch decoder +
  // tokenizer.bin); every other bundle stays on the whisper pipeline.
  const bool is_moonshine =
      manifest.ok() && manifest.value().get("architecture") == "moonshine";
  if (is_moonshine) {
    if (options.kv_cache) {
      log_line(LogLevel::Warning,
               "asr: kv_cache is a whisper-bundle option; ignored for moonshine bundles");
    }
    auto impl = std::make_unique<Impl>();
    impl->options = options;
    impl->moonshine = true;

    auto enc_backend = dnn::createBackend(options.backend.empty() ? "onnxruntime" : options.backend);
    if (!enc_backend) {
      return Status::error(StatusCode::BackendError,
                           "asr: failed to create ORT backend (moonshine encoder)");
    }
    impl->ms_encoder = dnn::Session(std::move(enc_backend));
    if (auto st = impl->ms_encoder.load(options.model_path + "/encoder_model.ort"); !st.ok()) {
      return Status::error(StatusCode::BackendError,
                           "asr: failed to load moonshine encoder: " + options.model_path);
    }
    auto dec_backend = dnn::createBackend(options.backend.empty() ? "onnxruntime" : options.backend);
    if (!dec_backend) {
      return Status::error(StatusCode::BackendError,
                           "asr: failed to create ORT backend (moonshine decoder)");
    }
    impl->ms_decoder = dnn::Session(std::move(dec_backend));
    if (auto st = impl->ms_decoder.load(options.model_path + "/decoder_model_merged.ort");
        !st.ok()) {
      return Status::error(StatusCode::BackendError,
                           "asr: failed to load moonshine decoder: " + options.model_path);
    }
    if (auto st = impl->ms_tokenizer.load(options.model_path + "/tokenizer.bin"); !st.ok()) {
      return Status::error(StatusCode::BackendError, "asr: " + st.message());
    }

    Recognizer recognizer;
    recognizer.impl_ = std::move(impl);
    return recognizer;
  }

  // `architecture = sherpa-zipformer-transducer` selects the sherpa offline
  // transducer path: encoder/decoder/joiner int8 ONNX sessions + tokens.txt,
  // with filenames declared in the MANIFEST (a bundle must be self-describing
  // — sherpa-onnx releases carry epoch-tagged names).
  const bool is_sherpa = manifest.ok() &&
                         manifest.value().get("architecture") ==
                             "sherpa-zipformer-transducer";
  if (is_sherpa) {
    const auto& mf = manifest.value();
    // Resolve each declared file against the bundle dir through the manifest's
    // path check (FB-5) — a crafted MANIFEST must not be able to point at files
    // outside the bundle via "../" or an absolute path.
    auto resolve = [&](const char* key, std::string& out) -> Status {
      auto path = mf.resolveInBundle(options.model_path, key);
      if (!path.ok()) {
        return Status::error(StatusCode::InvalidArg, "asr: " + path.status().message());
      }
      out = path.value();
      return Status::OK();
    };
    std::string encoder_file, decoder_file, joiner_file, tokens_file;
    if (auto st = resolve("encoder", encoder_file); !st.ok()) {
      return st;
    }
    if (auto st = resolve("decoder", decoder_file); !st.ok()) {
      return st;
    }
    if (auto st = resolve("joiner", joiner_file); !st.ok()) {
      return st;
    }
    if (auto st = resolve("tokens", tokens_file); !st.ok()) {
      return st;
    }

    auto impl = std::make_unique<Impl>();
    impl->options = options;
    impl->sherpa = true;

    auto load_session = [&](dnn::Session& session, const std::string& path,
                            const char* what) -> Status {
      auto backend = dnn::createBackend(options.backend.empty() ? "onnxruntime" : options.backend);
      if (!backend) {
        return Status::error(StatusCode::BackendError,
                             std::string("asr: failed to create ORT backend (sherpa ") +
                                 what + ")");
      }
      session = dnn::Session(std::move(backend));
      auto st = session.load(path);
      if (!st.ok()) {
        return Status::error(StatusCode::BackendError,
                             std::string("asr: failed to load sherpa ") + what +
                                 ": " + path);
      }
      return Status::OK();
    };
    if (auto st = load_session(impl->sh_encoder, encoder_file, "encoder"); !st.ok()) {
      return st;
    }
    if (auto st = load_session(impl->sh_decoder, decoder_file, "decoder"); !st.ok()) {
      return st;
    }
    if (auto st = load_session(impl->sh_joiner, joiner_file, "joiner"); !st.ok()) {
      return st;
    }
    if (auto st = impl->sh_tokenizer.load(tokens_file); !st.ok()) {
      return Status::error(StatusCode::BackendError, "asr: " + st.message());
    }

    Recognizer recognizer;
    recognizer.impl_ = std::move(impl);
    return recognizer;
  }

  auto impl = std::make_unique<Impl>();
  impl->options = options;

  auto encoder_backend = dnn::createBackend(options.backend.empty() ? "onnxruntime" : options.backend);
  if (!encoder_backend) {
    return Status::error(StatusCode::BackendError, "asr: failed to create ORT backend");
  }
  impl->encoder = dnn::Session(std::move(encoder_backend));
  const std::string encoder_path = options.model_path + "/encoder_model.onnx";
  auto load_status = impl->encoder.load(encoder_path);
  if (!load_status.ok()) {
    return Status::error(StatusCode::BackendError, "asr: failed to load encoder: " + encoder_path);
  }

  auto decoder_backend = dnn::createBackend(options.backend.empty() ? "onnxruntime" : options.backend);
  if (!decoder_backend) {
    return Status::error(StatusCode::BackendError, "asr: failed to create decoder backend");
  }
  impl->decoder = dnn::Session(std::move(decoder_backend));
  const std::string decoder_path = options.model_path + "/decoder_model.onnx";
  load_status = impl->decoder.load(decoder_path);
  if (!load_status.ok()) {
    return Status::error(StatusCode::BackendError, "asr: failed to load decoder: " + decoder_path);
  }

  // Optional KV-cache decoder (opt-in). Loading decoder_with_past_model.onnx
  // costs extra model-load time, so it is only loaded when the caller sets
  // Options.kv_cache — avoiding a regression for one-shot use.
  if (options.kv_cache) {
    auto past_backend = dnn::createBackend(options.backend.empty() ? "onnxruntime" : options.backend);
    if (!past_backend) {
      return Status::error(StatusCode::BackendError,
                           "asr: failed to create decoder_with_past backend");
    }
    impl->decoder_past = dnn::Session(std::move(past_backend));
    const std::string past_path = options.model_path + "/decoder_with_past_model.onnx";
    load_status = impl->decoder_past.load(past_path);
    if (!load_status.ok()) {
      return Status::error(StatusCode::BackendError,
                           "asr: failed to load decoder_with_past: " + past_path);
    }
    impl->decoder_past_ready = true;
  }

  // Tokenizer load is non-fatal: when vocab.json is missing/unreadable the
  // recognizer still transcribes and falls back to a token-count placeholder.
  impl->tokenizer_ready =
      impl->tokenizer.load(options.model_path + "/vocab.json",
                           options.model_path + "/merges.txt");

  Recognizer recognizer;
  recognizer.impl_ = std::move(impl);
  return recognizer;
}

StatusOr<Transcript> Recognizer::transcribe(const AudioBuffer& audio) {
  if (!impl_) {
    return Status::error(StatusCode::InvalidArg,
                         "asr: recognizer is not initialized (use Recognizer::create)");
  }
  if (audio.num_samples() == 0) {
    return Status::error(StatusCode::InvalidArg, "asr: empty audio buffer");
  }
  return impl_->run(audio);
}

// ─────────────────────────────────────────────────────────────────────────────
// Public API: transcribe (one-shot convenience wrapper over Recognizer)
// ─────────────────────────────────────────────────────────────────────────────

StatusOr<Transcript> transcribe(const AudioBuffer& audio, const Options& options) {
  auto recognizer = Recognizer::create(options);
  if (!recognizer.ok()) {
    return recognizer.status();
  }
  return recognizer.value().transcribe(audio);
}

}  // namespace asr
}  // namespace oa