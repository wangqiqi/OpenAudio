#pragma once

// G2P-lite front end for oa::tts (TASK-278, decision D1 route (d)+(a)): a
// voice-bundle lexicon (entries → phoneme symbols, generated offline with
// pypinyin via scripts/build_piper_lexicon.py) plus an in-tree longest-match
// tokenizer. No third-party code; unknown text is an explicit error, never
// a silent guess. Private to the module.

#include <oa/core/core.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace oa {
namespace tts {

/// Voice lexicon: entries (phrases/characters) mapped to phoneme symbols.
/// Phrase entries win longest-match over character entries — the D1
/// multi-pronunciation disambiguation ("银行" → y in 2 h ang 2 while
/// "行" alone → x ing 2).
struct Lexicon {
  std::map<std::string, std::vector<std::string>> entries;
  std::size_t max_key_bytes = 0;
};

/// Load "<entry>\tsym1 sym2 ..." lines. Every symbol must be a key of
/// `symbol_to_id` (the voice's phoneme_id_map) — a mismatched lexicon would
/// silently corrupt the id space, so it is a load error instead.
Status loadLexicon(const std::string& path,
                   const std::map<std::string, std::int64_t>& symbol_to_id,
                   Lexicon* out);

/// Text → full synthesis id sequence: skip ASCII whitespace, tokenize by
/// longest lexicon match, map symbols to ids, wrap in BOS/EOS. Characters
/// without a covering entry are collected and reported together (the
/// message lists the first few and names the unsupported class, e.g.
/// digits/latin) — no silent degradation.
StatusOr<std::vector<std::int64_t>> textToPhonemeIds(
    const std::string& text, const Lexicon& lexicon,
    const std::map<std::string, std::int64_t>& symbol_to_id,
    std::int64_t bos_id, std::int64_t eos_id);

}  // namespace tts
}  // namespace oa
