#include "transcript.hpp"

#include "whisper.hpp"  // BPETokenizer full type (decode_tokens) + token
                        // constants (kEndOfText / kNoTimestamps) — route B
                        // shares whisper's token semantics

#include <oa/analysis/analysis.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace oa {
namespace asr {
namespace {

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

}  // namespace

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

}  // namespace asr
}  // namespace oa
