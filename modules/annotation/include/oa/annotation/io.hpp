#pragma once

// Extension-dispatched document I/O — the one entry point per direction
// so callers (samples, bindings, tools) do not re-derive the format
// switch. Lived only in the annotator sample before; libraryized in
// review-2026-12.md P2.

#include <oa/annotation/types.hpp>

#include <string>

namespace oa {
namespace annotation {

/// Loads by extension: `.json` → JSON v2 (an empty extension also
/// loads JSON v2 — the mirror of save_doc_any's default, so a document
/// saved without an extension reads back); `.txt` → v1 line format
/// (frames on a point tier, requires `sample_rate` > 0, tier named
/// `v1_tier`); `.TextGrid`/`.textgrid` → Praat; `.rttm` / `.ctm` →
/// NIST. Unknown extension is InvalidArg; any other error passes
/// through from the underlying loader unchanged.
Status load_doc_any(const std::string& path, Document& doc, int sample_rate = 0,
                    const std::string& v1_tier = "markers");

/// Saves by extension: `.json` → JSON v2 (an empty extension also
/// saves JSON v2 — the source-of-truth format); `.TextGrid`/
/// `.textgrid` / `.rttm` / `.ctm` → the named format. Unknown
/// extension is InvalidArg; per-format tier requirements are the
/// savers' own (rttm: "speaker", ctm: "words" by default).
Status save_doc_any(const std::string& path, const Document& doc);

}  // namespace annotation
}  // namespace oa
