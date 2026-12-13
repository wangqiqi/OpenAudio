#pragma once

// JSON v2 — the native annotation exchange format for oa::annotation
// (source of truth; TextGrid/RTTM/CTM are lossy projections of it).
//
// Schema (version 2):
//   {
//     "format": "oa-annotation",
//     "version": 2,
//     "audio": { "path": "...", "sample_rate": 16000, "duration_sec": 3.2 },
//     "tiers": [
//       {
//         "name": "events",
//         "kind": "span" | "speaker" | "transcription" | "point",
//         "labels": ["speech", "noise"],          // optional; empty = free-form
//         "intervals": [
//           { "start": 0.2, "end": 1.8, "label": "speech",
//             "meta": { "src": "vad" } }          // meta optional
//         ]
//       }
//     ]
//   }
//
// Also provides a compatibility reader for the legacy oa-gui-annotations
// v1 line format (frames → point tier, see load_v1_annotations()).

#include <oa/annotation/types.hpp>

#include <string>

namespace oa {
namespace annotation {

/// Writes `doc` as JSON v2 (deterministic key order, 2-space indent,
/// UTF-8, no trailing whitespace). Fails with IoError when the file
/// cannot be opened/written.
Status save_json(const std::string& path, const Document& doc);

/// Reads a JSON v2 file into `doc`, replacing its contents. The file is
/// parsed completely before `doc` is touched (a malformed file leaves
/// `doc` unchanged). A legacy v1 file is rejected here with a hint —
/// use load_v1_annotations() for those.
Status load_json(const std::string& path, Document& doc);

/// Compatibility read for the legacy oa-gui-annotations v1 line format
/// written by oa::gui::save_annotations():
///   line 1: "# oa-gui-annotations v1"
///   then:   "<frame>[ <text>]"   (# / blank lines ignored, CRLF ok)
///
/// Frames are sample indices; they are converted to seconds via
/// `sample_rate` (must be > 0) and land as zero-length point intervals
/// on a Point tier named `tier_name`. The v1 text becomes the interval
/// label and the original frame index is kept in meta["frame"], so a
/// v1 file round-trips losslessly.
Status load_v1_annotations(const std::string& path, Document& doc,
                           int sample_rate,
                           const std::string& tier_name = "markers");

}  // namespace annotation
}  // namespace oa