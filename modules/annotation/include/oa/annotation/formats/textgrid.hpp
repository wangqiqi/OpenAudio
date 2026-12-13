#pragma once

// Praat TextGrid I/O for oa::annotation documents.
//
// TextGrid is the de-facto standard for speech annotation interchange
// (Praat, and most corpora toolchains). Public format spec — no code or
// data taken from any GPL implementation.
//
// Mapping (TextGrid export is intentionally LOSSY — JSON v2 is the
// source of truth):
//   TierKind::Point        → TextTier     (points: number/mark)
//   Span/Speaker/          → IntervalTier (xmin/xmax/text)
//   Transcription
//   LabelSet               → dropped (TextGrid has no label vocabulary)
//   Interval::meta         → dropped
//   TierKind refinement    → lost (IntervalTier imports as Span)
//
// Reader accepts both Praat writings:
//   long form:  intervals: size = N  +  intervals [i]: xmin/xmax/text blocks
//   short form: intervals: t0 t1 "text" t0 t1 "text" ...
// and likewise points:/points [i]: number/mark for TextTier. Writer emits
// the long form only.

#include <oa/annotation/types.hpp>

#include <string>

namespace oa {
namespace annotation {

/// Writes `doc` as a TextGrid (long form). The top-level xmax uses
/// doc.audio().duration_sec when > 0, otherwise the largest interval end
/// in the document (0 when the document is empty). Fails with IoError on
/// open/write problems.
Status save_textgrid(const std::string& path, const Document& doc);

/// Reads a TextGrid (long or short form) into `doc`, replacing its
/// contents atomically. Unsupported item classes (anything but
/// IntervalTier/TextTier) and malformed files are rejected with
/// InvalidArg. Per-tier xmin/xmax bounds are informational and ignored;
/// the top-level xmax becomes audio().duration_sec.
Status load_textgrid(const std::string& path, Document& doc);

}  // namespace annotation
}  // namespace oa