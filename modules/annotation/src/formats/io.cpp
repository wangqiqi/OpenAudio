#include "oa/annotation/io.hpp"

#include <oa/annotation/formats/ctm.hpp>
#include <oa/annotation/formats/json.hpp>
#include <oa/annotation/formats/rttm.hpp>
#include <oa/annotation/formats/textgrid.hpp>

#include <cctype>

namespace oa {
namespace annotation {
namespace {

/// Lowercased extension, empty when there is none ("dir.v2/file" has no
/// extension — the dot must come after the last separator).
std::string lower_ext(const std::string& path) {
  const auto dot = path.find_last_of('.');
  const auto sep = path.find_last_of("/\\");
  if (dot == std::string::npos || (sep != std::string::npos && dot < sep)) {
    return {};
  }
  std::string ext = path.substr(dot + 1);
  for (char& c : ext) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return ext;
}

}  // namespace

Status load_doc_any(const std::string& path, Document& doc, int sample_rate,
                    const std::string& v1_tier) {
  const std::string ext = lower_ext(path);
  // Empty extension loads as JSON v2 — the mirror of save_doc_any's
  // default, so a document saved without an extension reads back.
  if (ext == "json" || ext.empty()) return load_json(path, doc);
  if (ext == "txt") return load_v1_annotations(path, doc, sample_rate, v1_tier);
  if (ext == "textgrid") return load_textgrid(path, doc);
  if (ext == "rttm") return load_rttm(path, doc);
  if (ext == "ctm") return load_ctm(path, doc);
  return Status::error(StatusCode::InvalidArg,
                       "unknown annotation format for '" + path +
                           "' (expected .json/.txt/.TextGrid/.rttm/.ctm)");
}

Status save_doc_any(const std::string& path, const Document& doc) {
  const std::string ext = lower_ext(path);
  if (ext == "json" || ext.empty()) return save_json(path, doc);
  if (ext == "textgrid") return save_textgrid(path, doc);
  if (ext == "rttm") return save_rttm(path, doc);
  if (ext == "ctm") return save_ctm(path, doc);
  return Status::error(StatusCode::InvalidArg,
                       "unknown save format for '" + path +
                           "' (expected .json/.TextGrid/.rttm/.ctm)");
}

}  // namespace annotation
}  // namespace oa
