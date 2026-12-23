// JSON v2 format I/O for oa::annotation, plus the legacy v1 line-format
// compatibility reader. Hand-rolled minimal JSON parser/writer (no
// third-party deps — AGENTS hard rule 1); only the subset the schema
// needs is supported. The JSON value/parser lives in json_parser.hpp/.cpp
// and the schema mapping in json_schema.hpp/.cpp (TASK-328 split).

#include <oa/annotation/formats/json.hpp>

#include <oa_internal/atomic_write.hpp>

#include "json_parser.hpp"
#include "json_schema.hpp"

#include <fstream>
#include <sstream>
#include <utility>
#include <vector>

namespace oa {
namespace annotation {

namespace {

// ---------------------------------------------------------------------------
// v1 line-format compatibility
// ---------------------------------------------------------------------------

constexpr const char kV1Header[] = "# oa-gui-annotations v1";

void strip_cr(std::string& line) {
  if (!line.empty() && line.back() == '\r') {
    line.pop_back();
  }
}

}  // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

Status save_json(const std::string& path, const Document& doc) {
  std::string text;
  document_to_json(doc, text);  // total function, always OK

  // Atomic replace: the previous file stays intact until the new content is
  // fully written to "<path>.tmp" and renamed over the target.
  return internal::atomic_write_text(path, text, "save_json");
}

Status load_json(const std::string& path, Document& doc) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return Status::error(StatusCode::IoError,
                         "load_json: cannot open '" + path + "'");
  }
  std::ostringstream ss;
  ss << in.rdbuf();
  const std::string content = ss.str();
  if (!in && !in.eof()) {
    return Status::error(StatusCode::IoError,
                         "load_json: read failed for '" + path + "'");
  }

  // Legacy v1 files get a helpful rejection instead of a parse error.
  if (content.rfind("# oa-gui-annotations", 0) == 0) {
    return Status::error(
        StatusCode::InvalidArg,
        "load_json: legacy v1 file '" + path +
        "'; use load_v1_annotations() instead");
  }

  JParser parser(content);
  JValue root;
  if (Status st = parser.parse(root); !st.ok()) {
    return Status::error(StatusCode::InvalidArg,
                         "load_json: '" + path + "': " + st.message());
  }
  if (Status st = json_to_document(root, doc); !st.ok()) {
    return Status::error(st.code(), "load_json: '" + path + "': " + st.message());
  }
  return Status::OK();
}

Status load_v1_annotations(const std::string& path, Document& doc,
                           int sample_rate, const std::string& tier_name) {
  if (sample_rate <= 0) {
    return Status::error(StatusCode::InvalidArg,
                         "load_v1_annotations: sample_rate must be > 0");
  }
  if (tier_name.empty()) {
    return Status::error(StatusCode::InvalidArg,
                         "load_v1_annotations: tier name must not be empty");
  }

  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return Status::error(StatusCode::IoError,
                         "load_v1_annotations: cannot open '" + path + "'");
  }

  std::string line;
  if (!std::getline(in, line)) {
    return Status::error(StatusCode::InvalidArg,
                         "load_v1_annotations: empty file '" + path + "'");
  }
  strip_cr(line);
  if (line != kV1Header) {
    if (line.rfind("# oa-gui-annotations v", 0) == 0) {
      return Status::error(StatusCode::InvalidArg,
                           "load_v1_annotations: unsupported version in '" +
                               path + "'");
    }
    return Status::error(StatusCode::InvalidArg,
                         "load_v1_annotations: bad header in '" + path + "'");
  }

  // Parse everything first; only touch the model on full success.
  struct V1Item {
    long long frame = 0;
    std::string text;
  };
  std::vector<V1Item> items;
  int line_no = 1;
  while (std::getline(in, line)) {
    ++line_no;
    strip_cr(line);
    if (line.empty() || line[0] == '#') {
      continue;
    }

    const std::size_t sp = line.find(' ');
    const std::string frame_tok =
        (sp == std::string::npos) ? line : line.substr(0, sp);
    const std::string text =
        (sp == std::string::npos) ? std::string() : line.substr(sp + 1);

    const std::string where = path + ":" + std::to_string(line_no);
    if (frame_tok.empty()) {
      return Status::error(StatusCode::InvalidArg,
                           "load_v1_annotations: missing frame at " + where);
    }
    long long value = 0;
    for (const char c : frame_tok) {
      if (c < '0' || c > '9') {
        return Status::error(StatusCode::InvalidArg,
                             "load_v1_annotations: bad frame '" + frame_tok +
                                 "' at " + where);
      }
      value = value * 10 + (c - '0');
      if (value > 1000000000000000LL) {  // 1e15 — far beyond any real file
        return Status::error(StatusCode::InvalidArg,
                             "load_v1_annotations: frame out of range at " +
                                 where);
      }
    }
    items.push_back(V1Item{value, text});
  }

  Document built;
  built.audio().sample_rate = sample_rate;
  Tier tier;
  tier.name = tier_name;
  tier.kind = TierKind::Point;
  if (Status st = built.add_tier(std::move(tier)); !st.ok()) {
    return st;
  }
  double max_t = 0.0;
  for (const V1Item& item : items) {
    const double t = static_cast<double>(item.frame) /
                     static_cast<double>(sample_rate);
    Interval iv;
    iv.start = t;
    iv.end = t;
    iv.label = item.text;
    iv.meta["frame"] = std::to_string(item.frame);
    if (Status st = built.add_interval(tier_name, std::move(iv)); !st.ok()) {
      return st;
    }
    if (t > max_t) {
      max_t = t;
    }
  }
  built.audio().duration_sec = max_t;

  doc = std::move(built);
  return Status::OK();
}

}  // namespace annotation
}  // namespace oa