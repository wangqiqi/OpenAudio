#pragma once

// Module-private post-transcript helpers shared by the three ASR families
// (whisper / sherpa / moonshine). Header-only, mirroring kaldi_fbank.h's
// precedent, so it stays out of the CMake SOURCES list. The two routines were
// previously duplicated verbatim across the family .cpp files (S-1); folding
// them here is a pure structural move — the algorithms are byte-identical to
// the sherpa.cpp originals, pinned by oa_test_golden / oa_test_asr /
// oa_test_moonshine.
//
// Not installed and not part of the public ABI: include from a module .cpp only.

#include <oa/asr/asr.hpp>  // Word / Segment

#include <cstddef>
#include <string>
#include <vector>

namespace oa {
namespace asr {

/// Trim ASCII whitespace (' ', '\t', '\n', '\r') from both ends.
inline std::string trim_ws(const std::string& s) {
  const auto is_ws = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
  std::size_t b = 0, e = s.size();
  while (b < e && is_ws(s[b])) ++b;
  while (e > b && is_ws(s[e - 1])) --e;
  return s.substr(b, e - b);
}

/// Split `seg.text` on spaces and distribute [start, end] across the words by
/// character proportion (the transducer / whisper paths carry no per-word
/// timing). Appends each word to both `seg.words` and the transcript-wide
/// `all`. A segment shorter than 255… empty text contributes nothing. The last
/// word's end is clamped to `end` so spans stay gapless.
inline void append_proportioned_words(Segment& seg, std::vector<Word>& all, double start,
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

}  // namespace asr
}  // namespace oa