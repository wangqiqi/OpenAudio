#pragma once

// NIST CTM (Conversational Time Marked) I/O for oa::annotation —
// word-level timestamp exchange format. Public NIST format spec; no
// third-party code.
//
// CTM record (whitespace-separated):
//   <fileid> <channel> <start> <duration> <confidence> <token>
//
// Mapping (CTM export is LOSSY — JSON v2 is the source of truth):
//   Interval.label      → <token> (internal whitespace flattened to '_')
//   Interval.meta       → "confidence" survives when present and numeric
//   Tier labels/kind    → not represented
//   audio.sample_rate   → not represented
//   audio.path          → <fileid> is its basename (format constraint)
//
// Reader: lines starting with '#' are comments; fields beyond the 6th
// are ignored. Confidence "NA" (or non-numeric) is dropped.

#include <oa/annotation/types.hpp>

#include <string>

namespace oa {
namespace annotation {

/// Writes the named tier (default "words") as CTM records, sorted by
/// start time. Fails with InvalidArg when the tier is missing, IoError
/// on file problems.
Status save_ctm(const std::string& path, const Document& doc,
                const std::string& tier_name = "words");

/// Reads CTM into `doc`, replacing its contents atomically: one tier
/// named `tier_name` (kind Transcription) with one interval per record.
/// audio().path becomes the <fileid> of the first record; duration_sec
/// the largest (start + duration).
Status load_ctm(const std::string& path, Document& doc,
                const std::string& tier_name = "words");

}  // namespace annotation
}  // namespace oa