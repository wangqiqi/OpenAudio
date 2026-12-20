// G2P-lite implementation (see g2p.hpp).

#include "g2p.hpp"

#include <algorithm>
#include <fstream>
#include <vector>

namespace oa {
namespace tts {
namespace {

std::string trim_g2p(const std::string& s) {
  const auto is_ws = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
  std::size_t b = 0, e = s.size();
  while (b < e && is_ws(s[b])) ++b;
  while (e > b && is_ws(s[e - 1])) --e;
  return s.substr(b, e - b);
}

/// Byte length of the UTF-8 character starting at (or covering) offset i:
/// the scan may land mid-character when a lexicon key is a prefix of a
/// longer one; walk back to the lead byte first.
std::size_t utf8_char_len(const std::string& s, std::size_t i) {
  while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) {
    --i;  // walk back to the lead byte
  }
  if (i >= s.size()) {
    return 1;
  }
  const unsigned char lead = static_cast<unsigned char>(s[i]);
  if ((lead & 0xE0) == 0xC0) return 2;
  if ((lead & 0xF0) == 0xE0) return 3;
  if ((lead & 0xF8) == 0xF0) return 4;
  return 1;
}

}  // namespace

Status loadLexicon(const std::string& path,
                   const std::map<std::string, std::int64_t>& symbol_to_id,
                   Lexicon* out) {
  std::ifstream ifs(path);
  if (!ifs) {
    return Status::error(StatusCode::IoError, "tts: cannot open lexicon: " + path);
  }
  *out = Lexicon{};
  std::string line;
  std::size_t line_no = 0;
  while (std::getline(ifs, line)) {
    ++line_no;
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    const std::size_t tab = line.find('\t');
    if (tab == std::string::npos) {
      continue;  // blank/no-entry line
    }
    const std::string entry = trim_g2p(line.substr(0, tab));
    if (entry.empty()) {
      return Status::error(StatusCode::IoError,
                           "tts: empty lexicon entry at " + path + ":" +
                               std::to_string(line_no));
    }
    std::vector<std::string> symbols;
    std::size_t pos = tab + 1;
    while (pos <= line.size()) {
      const std::size_t next = line.find(' ', pos);
      const std::string sym =
          trim_g2p(line.substr(pos, next == std::string::npos ? std::string::npos : next - pos));
      if (!sym.empty()) {
        if (!symbol_to_id.count(sym)) {
          return Status::error(StatusCode::IoError,
                               "tts: lexicon symbol '" + sym + "' not in the voice's "
                               "phoneme_id_map at " + path + ":" +
                                   std::to_string(line_no));
        }
        symbols.push_back(sym);
      }
      if (next == std::string::npos) {
        break;
      }
      pos = next + 1;
    }
    if (symbols.empty()) {
      return Status::error(StatusCode::IoError,
                           "tts: lexicon entry without symbols at " + path + ":" +
                               std::to_string(line_no) + ": " + entry);
    }
    out->max_key_bytes = std::max(out->max_key_bytes, entry.size());
    out->entries[entry] = std::move(symbols);  // last duplicate wins
  }
  if (out->entries.empty()) {
    return Status::error(StatusCode::IoError, "tts: empty lexicon: " + path);
  }
  return Status::OK();
}

StatusOr<std::vector<std::int64_t>> textToPhonemeIds(
    const std::string& text, const Lexicon& lexicon,
    const std::map<std::string, std::int64_t>& symbol_to_id,
    std::int64_t bos_id, std::int64_t eos_id) {
  std::vector<std::int64_t> ids;
  std::vector<std::string> oov;

  const auto is_ws = [](char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
  };
  std::size_t i = 0;
  while (i < text.size()) {
    if (is_ws(text[i])) {
      ++i;
      continue;
    }
    // Longest lexicon match over the byte window (lexicon keys are UTF-8
    // whole entries; a window shorter than a character never matches).
    std::size_t window = std::min(lexicon.max_key_bytes, text.size() - i);
    std::vector<std::string>* matched = nullptr;
    while (window > 0) {
      const std::string candidate = text.substr(i, window);
      const auto it = lexicon.entries.find(candidate);
      if (it != lexicon.entries.end()) {
        matched = const_cast<std::vector<std::string>*>(&it->second);
        break;
      }
      --window;
    }
    if (matched != nullptr) {
      for (const std::string& sym : *matched) {
        ids.push_back(symbol_to_id.at(sym));
      }
      i += window;
      continue;
    }
    // No entry: record the whole UTF-8 character as OOV and skip it.
    const std::size_t len = utf8_char_len(text, i);
    oov.push_back(text.substr(i, len));
    i += len;
  }

  if (!oov.empty()) {
    std::string message = "tts: no lexicon entry for ";
    for (std::size_t k = 0; k < oov.size() && k < 5; ++k) {
      if (k > 0) {
        message += " ";
      }
      message += "'" + oov[k] + "'";
    }
    if (oov.size() > 5) {
      message += " (+ " + std::to_string(oov.size() - 5) + " more)";
    }
    message += " — characters outside the voice lexicon are not supported "
               "(digits/latin letters need the pre-phonemized lexicon route)";
    return Status::error(StatusCode::InvalidArg, message);
  }

  ids.insert(ids.begin(), bos_id);
  ids.push_back(eos_id);
  return ids;
}

}  // namespace tts
}  // namespace oa
