#pragma once

// whisper family private surface: the BPE tokenizer, the model constants and
// the family facade. The shell (asr.cpp), whisper.cpp and transcript.cpp all
// include this header — which is why it holds declarations only: the BPE
// method bodies and the mutable token containers live in whisper.cpp so a
// header change does not recompile the module's world. The facade signature
// mirrors the moonshine/sherpa family contract (asr.cpp shell owns MANIFEST
// admission and session loading, the family owns inference).

#include <oa/asr/asr.hpp>

#include <string>
#include <unordered_map>
#include <vector>

namespace oa {
namespace dnn {
class Session;  // facade parameter only; the full type stays in oa/dnn/dnn.hpp
}

namespace asr {

// ─────────────────────────────────────────────────────────────────────────────
// Minimal BPE tokenizer for whisper
// ─────────────────────────────────────────────────────────────────────────────

struct BPETokenizer {
  std::unordered_map<std::string, int> vocab;
  std::unordered_map<int, std::string> inv_vocab;

  bool load(const std::string& vocab_path, const std::string& merges_path);
  std::string decode_id(int id) const;
  std::string decode_tokens(const std::vector<int>& ids) const;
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

inline bool is_timestamp_token(int id) {
  return id >= kTimestampBegin && id <= kTimestampEnd && id != kNoTimestamps;
}

inline double timestamp_seconds(int id) {
  return static_cast<double>(id - kTimestampBegin) * 0.02;
}

// whisper-tiny has 4 decoder layers; the with-past decoder caches one
// self-attention key/value pair per layer (plus fixed encoder cross-attention
// key/values). A different whisper size would need this adjusted.
constexpr int kDecoderLayers = 4;

// ─────────────────────────────────────────────────────────────────────────────
// Family facade (implemented in whisper.cpp)
// ─────────────────────────────────────────────────────────────────────────────

/// Full whisper inference: log-mel preprocessing, prefix build and greedy
/// (or KV-cached) decoding, then route B transcript assembly. `decoder_past`
/// is the with-past decoder session, or null when Options.kv_cache is off;
/// `tokenizer` is null when vocab.json failed to load (word timing degrades
/// to the shell's placeholder fallback, same as before the split). `language`
/// selects the start-of-transcript prefix token (falls back to "en").
StatusOr<Transcript> whisper_transcribe(dnn::Session& encoder,
                                        dnn::Session& decoder,
                                        dnn::Session* decoder_past,
                                        const BPETokenizer* tokenizer,
                                        const std::string& language,
                                        const AudioBuffer& audio);

}  // namespace asr
}  // namespace oa
