#pragma once

// Route B transcript assembly (the only in-tree alignment path per the
// SPRINT-16 adjudication): whisper timestamp tokens → segments,
// character-proportioned words, energy-valley snapping. Split out of asr.cpp
// so the MAE calibration evolves here instead of in the family plumbing.

#include <oa/asr/asr.hpp>
#include <oa/analysis/analysis.hpp>

#include <vector>

namespace oa {
namespace analysis {
struct VadResult;  // pointer parameter only; the full type stays in analysis.hpp
}

namespace asr {

struct BPETokenizer;  // full type in whisper.hpp (token constants too — route
                      // B shares whisper's token semantics)

/// Build a Transcript from decoded tokens. Segment bounds come from whisper
/// timestamp tokens ((id - 50314) * 0.02 s, clamped to the clip duration);
/// when the model suppresses timestamps the whole clip is one segment. Words
/// inside a segment split by whitespace with time distributed by character
/// proportion, then nudged onto nearby frame-energy valleys when `vad` is
/// provided (route B refinement, TASK-280). `total_seconds` bounds every
/// timestamp.
Transcript build_transcript(const std::vector<int>& tokens, double total_seconds,
                            const BPETokenizer* tokenizer,
                            const analysis::VadResult* vad);

}  // namespace asr
}  // namespace oa
