#include "whisper.hpp"

#include "transcript.hpp"

#include <oa/analysis/analysis.hpp>
#include <oa/core/log.hpp>
#include <oa/dnn/dnn.hpp>
#include <oa/dsp/mono.hpp>
#include <oa/dsp/resample.hpp>
#include <oa/dsp/stft.hpp>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <unordered_set>

namespace oa {
namespace asr {

// BPE method bodies live here, not in the header: whisper.hpp is included by
// three TUs (shell, this file, transcript.cpp) and every header line costs a
// recompile in all of them.

bool BPETokenizer::load(const std::string& vocab_path, const std::string& merges_path) {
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

std::string BPETokenizer::decode_id(int id) const {
  auto it = inv_vocab.find(id);
  return it != inv_vocab.end() ? it->second : "";
}

std::string BPETokenizer::decode_tokens(const std::vector<int>& ids) const {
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

namespace {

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

StatusOr<dnn::Tensor> preprocessAudio(const AudioBuffer& audio) {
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
}  // namespace

StatusOr<Transcript> whisper_transcribe(dnn::Session& encoder,
                                        dnn::Session& decoder,
                                        dnn::Session* decoder_past,
                                        const BPETokenizer* tokenizer,
                                        const std::string& language,
                                        const AudioBuffer& audio) {
    auto mel_result = preprocessAudio(audio);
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
    const std::string lang = language.empty() ? "en" : language;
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
        decoder_past != nullptr
            ? greedyDecodeKV(decoder, *decoder_past, encoder_hidden, prefix, 128)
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
      AudioBuffer mono_16k;
      if (audio.sample_rate() != kSampleRate) {
        auto rs = dsp::resample(audio, kSampleRate);
        if (rs.ok()) {
          mono_16k = std::move(rs.value());
        }
      } else {
        mono_16k = audio.clone();
      }
      if (mono_16k.num_channels() > 1) {
        const std::vector<float> mono = dsp::mix_to_mono(mono_16k);
        mono_16k = AudioBuffer(mono.size(), AudioFormat{kSampleRate, 1});
        std::copy(mono.begin(), mono.end(), mono_16k.data());
      }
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
                                         tokenizer,
                                         vad ? &vad.value() : nullptr);
    if (tokenizer == nullptr) {
      // Tokenizer fallback: keep the old token-count placeholder, no times.
      result.segments.clear();
      result.words.clear();
      result.text = "decoded " + std::to_string(decoded_tokens.size()) + " tokens";
    }
    return result;
}

}  // namespace asr
}  // namespace oa
