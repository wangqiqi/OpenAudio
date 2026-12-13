#pragma once

// NIST RTTM (Rich Transcription Time Marked) I/O for oa::annotation —
// speaker-turn exchange format. Public NIST format spec; no third-party
// code.
//
// RTTM record (whitespace-separated):
//   SPEAKER <fileid> <channel> <uniqueid> <start> <duration> <ortho> <type> <cdr> <side>
//
// Mapping (RTTM export is LOSSY — JSON v2 is the source of truth):
//   Interval.label      → <uniqueid> field (diarization convention:
//                         the speaker id lives here; internal whitespace
//                         flattened to '_')
//   Interval.meta       → dropped, except "side" (written back when set)
//   Tier labels/kind    → not represented
//   audio.sample_rate   → not represented
//   audio.path          → <fileid> is its basename (format constraint)
//
// Reader: lines starting with '#' are comments; non-SPEAKER record
// types are skipped (forward compatibility). SPEAKER lines need at
// least 6 fields; trailing fields default to "NA"/"O".

#include <oa/annotation/types.hpp>

#include <string>

namespace oa {
namespace annotation {

/// Writes the named tier (default "speaker") as RTTM SPEAKER records,
/// sorted by start time. Fails with InvalidArg when the tier is missing,
/// IoError on file problems.
Status save_rttm(const std::string& path, const Document& doc,
                 const std::string& tier_name = "speaker");

/// Reads RTTM into `doc`, replacing its contents atomically: one Span
/// tier named `tier_name` (kind Speaker) with one interval per record.
/// audio().path becomes the <fileid> of the first record; duration_sec
/// the largest (start + duration). Non-SPEAKER records are skipped.
Status load_rttm(const std::string& path, Document& doc,
                 const std::string& tier_name = "speaker");

}  // namespace annotation
}  // namespace oa