#include "whisper.hpp"

#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>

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

}  // namespace asr
}  // namespace oa
