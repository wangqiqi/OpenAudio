#pragma once

// Module-private whisper decode + transcript assembly (S-1 split out of
// asr.cpp). Not installed and not part of the public ABI: include from a
// module .cpp only. BPETokenizer is held by value by Recognizer::Impl, so
// it must be a complete definition here, not a forward declaration.

#include <oa/analysis/analysis.hpp>  // analysis::VadResult (build_transcript)
#include <oa/asr/asr.hpp>            // Transcript / Word / Segment
#include <oa/dnn/dnn.hpp>            // dnn::Session / dnn::Tensor

#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

namespace oa {
namespace asr {

// ─────────────────────────────────────────────────────────────────────
// Minimal BPE tokenizer for whisper
// ─────────────────────────────────────────────────────────────────────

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

// ─────────────────────────────────────────────────────────────────────
// Whisper token constants
// ─────────────────────────────────────────────────────────────────────

constexpr int kStartOfTranscript = 50258;
constexpr int kEndOfText = 50257;
constexpr int kTranscribe = 50359;
constexpr int kNoTimestamps = 50363;
/// Timestamp tokens: ids [50314, 51813], each = (id - 50314) * 0.02 s.
constexpr int kTimestampBegin = 50314;
constexpr int kTimestampEnd = 51813;

inline std::unordered_map<std::string, int> kLanguageTokens = {
    {"en", 50259}, {"zh", 50260}, {"de", 50261}, {"es", 50262},
    {"ru", 50263}, {"ko", 50264}, {"fr", 50265}, {"ja", 50266},
    {"pt", 50267}, {"tr", 50268}, {"pl", 50269}
};  // C++17 inline: one definition across TUs (was a non-const ns-scope object)

// Greedy decode (full-prefix and KV-cache) and transcript assembly.
StatusOr<std::vector<int>> greedyDecode(dnn::Session& decoder,
                                         const dnn::Tensor& encoder_hidden,
                                         const std::vector<int>& prefix,
                                         int max_tokens);

StatusOr<std::vector<int>> greedyDecodeKV(dnn::Session& decoder,
                                           dnn::Session& decoder_past,
                                           const dnn::Tensor& encoder_hidden,
                                           const std::vector<int>& prefix,
                                           int max_tokens);

Transcript build_transcript(const std::vector<int>& tokens, double total_seconds,
                            const BPETokenizer* tokenizer,
                            const analysis::VadResult* vad);

}  // namespace asr
}  // namespace oa
