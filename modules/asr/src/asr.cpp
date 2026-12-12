#include <oa/asr/asr.hpp>
#include <oa/dnn/dnn.hpp>
#include <oa/features/mel.hpp>
#include <oa/dsp/resample.hpp>
#include <oa/dsp/mono.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <sstream>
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
          int id = std::stoi(val_str);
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

std::unordered_map<std::string, int> kLanguageTokens = {
    {"en", 50259}, {"zh", 50260}, {"de", 50261}, {"es", 50262},
    {"ru", 50263}, {"ko", 50264}, {"fr", 50265}, {"ja", 50266},
    {"pt", 50267}, {"tr", 50268}, {"pl", 50269}
};

// Tokens to suppress at the beginning (from config.json begin_suppress_tokens)
std::unordered_set<int> kBeginSuppressTokens = {220, 50257};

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

  features::MelOptions mel_opt;
  mel_opt.n_fft = kNfft;
  mel_opt.hop_length = kHopLength;
  mel_opt.win_length = kWinLength;
  mel_opt.n_mels = kNmel;
  mel_opt.fmin = 0.0f;
  mel_opt.fmax = 8000.0f;
  mel_opt.power = true;
  mel_opt.log_mel = true;
  mel_opt.center = true;

  auto mel_result = features::melSpectrogram(audio_for_mel, mel_opt);
  if (!mel_result.ok()) {
    return Status::error(StatusCode::InvalidArg, "asr: mel spectrogram failed: " + mel_result.status().message());
  }

  const auto& mel = mel_result.value();
  
  // DEBUG
  float mel_min = mel.data.empty() ? 0.0f : mel.data[0];
  float mel_max = mel_min;
  double mel_sum = 0.0;
  for (float v : mel.data) {
    mel_min = std::min(mel_min, v);
    mel_max = std::max(mel_max, v);
    mel_sum += v;
  }
  std::cerr << "DEBUG mel: shape=[" << mel.n_frames << "," << mel.n_bins << "] "
            << "min=" << mel_min << " max=" << mel_max 
            << " mean=" << (mel.data.empty() ? 0.0 : mel_sum / mel.data.size()) << std::endl;
  
  dnn::Tensor tensor;
  tensor.type = dnn::DataType::Float32;
  tensor.shape = {1, kNmel, kMaxTimeFrames};
  tensor.data.assign(kNmel * kMaxTimeFrames, 0.0f);

  int frames_to_copy = std::min(mel.n_frames, kMaxTimeFrames);
  for (int t = 0; t < frames_to_copy; ++t) {
    for (int m = 0; m < kNmel; ++m) {
      int src_idx = t * mel.n_bins + m;
      int dst_idx = m * kMaxTimeFrames + t;
      if (src_idx < static_cast<int>(mel.data.size())) {
        tensor.data[dst_idx] = mel.data[src_idx];
      }
    }
  }

  return tensor;
}

// ─────────────────────────────────────────────────────────────────────────────
// Greedy decode with token suppression
// ─────────────────────────────────────────────────────────────────────────────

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

    const auto& logits = outputs.value()[0];
    if (logits.data.empty()) {
      return Status::error(StatusCode::BackendError, "asr: empty logits");
    }

    // Logits shape: [batch=1, seq_len, vocab_size]
    int seq_len = logits.shape.size() >= 2 ? static_cast<int>(logits.shape[1]) : 1;
    const float* last_logits = logits.data.data() + (seq_len - 1) * kVocabSize;

    // Apply token suppression for early steps
    bool should_suppress = (step < 4);  // Suppress at beginning (first few generated tokens)
    
    // Find argmax with suppression
    int next_token = -1;
    float max_val = -std::numeric_limits<float>::max();
    for (int i = 0; i < kVocabSize; ++i) {
      if (should_suppress && kBeginSuppressTokens.count(i)) {
        continue;  // Skip suppressed tokens
      }
      if (last_logits[i] > max_val) {
        max_val = last_logits[i];
        next_token = i;
      }
    }

    if (next_token == -1) {
      return Status::error(StatusCode::BackendError, "asr: no valid token after suppression");
    }

    // DEBUG
    if (step < 5) {
      std::cerr << "DEBUG step " << step << ": selected token=" << next_token 
                << " logit=" << max_val << std::endl;
    }

    tokens.push_back(next_token);

    // Stop conditions
    if (next_token == kEndOfText) {
      break;
    }
  }

  return tokens;
}

}  // namespace

// ─────────────────────────────────────────────────────────────────────────────
// Public API: transcribe
// ─────────────────────────────────────────────────────────────────────────────

StatusOr<Transcript> transcribe(const AudioBuffer& audio, const Options& options) {
  if (options.model_path.empty()) {
    return Status::error(StatusCode::InvalidArg, "asr: model_path is empty");
  }

  auto encoder_backend = dnn::createBackend("onnxruntime");
  if (!encoder_backend) {
    return Status::error(StatusCode::BackendError, "asr: failed to create ORT backend");
  }

  dnn::Session encoder(std::move(encoder_backend));
  std::string encoder_path = options.model_path + "/encoder_model.onnx";
  auto load_status = encoder.load(encoder_path);
  if (!load_status.ok()) {
    return Status::error(StatusCode::BackendError, "asr: failed to load encoder: " + encoder_path);
  }

  auto decoder_backend = dnn::createBackend("onnxruntime");
  if (!decoder_backend) {
    return Status::error(StatusCode::BackendError, "asr: failed to create decoder backend");
  }

  dnn::Session decoder(std::move(decoder_backend));
  std::string decoder_path = options.model_path + "/decoder_model.onnx";
  load_status = decoder.load(decoder_path);
  if (!load_status.ok()) {
    return Status::error(StatusCode::BackendError, "asr: failed to load decoder: " + decoder_path);
  }

  auto mel_result = preprocessAudio(audio);
  if (!mel_result.ok()) {
    return Status::error(StatusCode::InvalidArg, "asr: audio preprocessing failed");
  }
  const auto& mel = mel_result.value();

  auto encoder_outputs = encoder.run({mel});
  
  if (!encoder_outputs.ok()) {
    return Status::error(StatusCode::BackendError, "asr: encoder run failed: " + encoder_outputs.status().message());
  }

  const auto& encoder_hidden = encoder_outputs.value()[0];
  
  // DEBUG
  std::cerr << "DEBUG encoder output: shape=[";
  for (auto d : encoder_hidden.shape) std::cerr << d << ",";
  std::cerr << "] data_size=" << encoder_hidden.data.size() << std::endl;

  std::vector<int> prefix = {kStartOfTranscript};
  std::string lang = options.language.empty() ? "en" : options.language;
  auto lang_it = kLanguageTokens.find(lang);
  if (lang_it != kLanguageTokens.end()) {
    prefix.push_back(lang_it->second);
  } else {
    prefix.push_back(kLanguageTokens["en"]);
  }
  prefix.push_back(kTranscribe);
  prefix.push_back(kNoTimestamps);

  auto tokens_result = greedyDecode(decoder, encoder_hidden, prefix, 128);
  if (!tokens_result.ok()) {
    return Status::error(StatusCode::BackendError, "asr: decoding failed");
  }

  const auto& tokens = tokens_result.value();

  BPETokenizer tokenizer;
  std::string vocab_path = options.model_path + "/vocab.json";
  std::string merges_path = options.model_path + "/merges.txt";
  
  Transcript result;
  if (tokenizer.load(vocab_path, merges_path)) {
    result.text = tokenizer.decode_tokens(tokens);
  } else {
    result.text = "decoded " + std::to_string(tokens.size()) + " tokens";
  }

  return result;
}

}  // namespace asr
}  // namespace oa