// JSON v2 schema mapping implementation (TASK-328 split out of
// formats/json.cpp). Pure structural move: the writer helpers, the tier-kind
// mapping, document_to_json and json_to_document are byte-for-byte the code
// that used to live in the json.cpp anonymous namespace; pinned by
// oa_test_annotation_json.

#include "json_schema.hpp"

#include <cmath>
#include <cstdio>
#include <iomanip>
#include <sstream>
#include <utility>
#include <vector>

namespace oa {
namespace annotation {
namespace {

// ---------------------------------------------------------------------------
// Writer helpers
// ---------------------------------------------------------------------------

std::string json_escape_string(const std::string& in) {
  std::string out;
  out += '"';
  for (const char ch : in) {
    const unsigned char u = static_cast<unsigned char>(ch);
    switch (ch) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      default:
        if (u < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04X", u);
          out += buf;
        } else {
          out += ch;  // printable / UTF-8 passes through
        }
    }
  }
  out += '"';
  return out;
}

std::string json_number(double v) {
  std::ostringstream ss;
  ss << std::setprecision(15) << v;
  return ss.str();
}

void json_indent(std::string& out, int depth) {
  out += '\n';
  out.append(static_cast<std::size_t>(depth) * 2, ' ');
}

// ---------------------------------------------------------------------------
// Schema mapping
// ---------------------------------------------------------------------------

bool tier_kind_from_string(const std::string& s, TierKind& out) {
  if (s == "span") { out = TierKind::Span; return true; }
  if (s == "speaker") { out = TierKind::Speaker; return true; }
  if (s == "transcription") { out = TierKind::Transcription; return true; }
  if (s == "point") { out = TierKind::Point; return true; }
  return false;
}

const char* kFormatId = "oa-annotation";

}  // namespace

Status document_to_json(const Document& doc, std::string& out) {
  out.clear();
  out += "{\n";
  out += "  \"format\": ";
  out += json_escape_string(kFormatId);
  out += ",\n  \"version\": 2,\n";

  // audio
  out += "  \"audio\": {\n";
  out += "    \"path\": ";
  out += json_escape_string(doc.audio().path);
  out += ",\n    \"sample_rate\": ";
  out += std::to_string(doc.audio().sample_rate);
  out += ",\n    \"duration_sec\": ";
  out += json_number(doc.audio().duration_sec);
  out += "\n  },\n";

  // tiers
  out += "  \"tiers\": [";
  const auto& tiers = doc.tiers();
  for (std::size_t i = 0; i < tiers.size(); ++i) {
    const Tier& tier = tiers[i];
    if (i > 0) {
      out += ',';
    }
    json_indent(out, 2);
    out += "{\n";
    out += "      \"name\": ";
    out += json_escape_string(tier.name);
    out += ",\n      \"kind\": ";
    out += json_escape_string(tier_kind_name(tier.kind));

    out += ",\n      \"labels\": [";
    for (std::size_t j = 0; j < tier.labels.labels.size(); ++j) {
      if (j > 0) {
        out += ", ";
      }
      out += json_escape_string(tier.labels.labels[j]);
    }
    out += "]";

    out += ",\n      \"intervals\": [";
    const auto& ivs = tier.intervals;
    for (std::size_t j = 0; j < ivs.size(); ++j) {
      const Interval& iv = ivs[j];
      if (j > 0) {
        out += ',';
      }
      json_indent(out, 4);
      out += "{\n";
      out += "        \"start\": ";
      out += json_number(iv.start);
      out += ",\n        \"end\": ";
      out += json_number(iv.end);
      out += ",\n        \"label\": ";
      out += json_escape_string(iv.label);
      if (!iv.meta.empty()) {
        out += ",\n        \"meta\": {";
        bool first = true;
        for (const auto& kv : iv.meta) {
          out += first ? "\n          " : ",\n          ";
          first = false;
          out += json_escape_string(kv.first);
          out += ": ";
          out += json_escape_string(kv.second);
        }
        out += "\n        }";
      }
      out += "\n        }";
    }
    out += "]";

    out += "\n    }";
  }
  if (!tiers.empty()) {
    out += "\n  ";
  }
  out += "]\n}\n";
  return Status::OK();
}

Status json_to_document(const JValue& root, Document& doc) {
  if (root.type != JType::Object) {
    return Status::error(StatusCode::InvalidArg, "json: root must be an object");
  }
  const JValue* format = root.find("format");
  if (format == nullptr || format->type != JType::String ||
      format->str != kFormatId) {
    return Status::error(StatusCode::InvalidArg,
                         "json: missing or wrong \"format\" (want \"" +
                         std::string(kFormatId) + "\")");
  }
  const JValue* version = root.find("version");
  if (version == nullptr || version->type != JType::Number ||
      version->num != 2.0) {
    return Status::error(StatusCode::InvalidArg,
                         "json: unsupported version (want 2)");
  }

  Document built;

  if (const JValue* audio = root.find("audio"); audio != nullptr) {
    if (audio->type != JType::Object) {
      return Status::error(StatusCode::InvalidArg, "json: \"audio\" must be an object");
    }
    if (const JValue* v = audio->find("path"); v != nullptr) {
      if (v->type != JType::String) {
        return Status::error(StatusCode::InvalidArg, "json: audio.path must be a string");
      }
      built.audio().path = v->str;
    }
    if (const JValue* v = audio->find("sample_rate"); v != nullptr) {
      if (v->type != JType::Number || v->num < 0 || v->num != std::floor(v->num)) {
        return Status::error(StatusCode::InvalidArg,
                             "json: audio.sample_rate must be a non-negative integer");
      }
      built.audio().sample_rate = static_cast<int>(v->num);
    }
    if (const JValue* v = audio->find("duration_sec"); v != nullptr) {
      if (v->type != JType::Number || v->num < 0) {
        return Status::error(StatusCode::InvalidArg,
                             "json: audio.duration_sec must be a non-negative number");
      }
      built.audio().duration_sec = v->num;
    }
  }

  if (const JValue* tiers = root.find("tiers"); tiers != nullptr) {
    if (tiers->type != JType::Array) {
      return Status::error(StatusCode::InvalidArg, "json: \"tiers\" must be an array");
    }
    for (const JValue& tj : tiers->arr) {
      if (tj.type != JType::Object) {
        return Status::error(StatusCode::InvalidArg, "json: tier must be an object");
      }
      Tier tier;
      const JValue* v = tj.find("name");
      if (v == nullptr || v->type != JType::String || v->str.empty()) {
        return Status::error(StatusCode::InvalidArg,
                             "json: tier.name must be a non-empty string");
      }
      tier.name = v->str;
      const std::string tname = tier.name;
      std::vector<Interval> pending_intervals;
      v = tj.find("kind");
      if (v == nullptr || v->type != JType::String ||
          !tier_kind_from_string(v->str, tier.kind)) {
        return Status::error(StatusCode::InvalidArg,
                             "json: tier.kind must be span/speaker/transcription/point");
      }
      if (const JValue* labels = tj.find("labels"); labels != nullptr) {
        if (labels->type != JType::Array) {
          return Status::error(StatusCode::InvalidArg,
                               "json: tier.labels must be an array");
        }
        for (const JValue& lj : labels->arr) {
          if (lj.type != JType::String) {
            return Status::error(StatusCode::InvalidArg,
                                 "json: tier.labels entries must be strings");
          }
          tier.labels.labels.push_back(lj.str);
        }
      }
      if (const JValue* intervals = tj.find("intervals"); intervals != nullptr) {
        if (intervals->type != JType::Array) {
          return Status::error(StatusCode::InvalidArg,
                               "json: tier.intervals must be an array");
        }
        for (const JValue& ij : intervals->arr) {
          if (ij.type != JType::Object) {
            return Status::error(StatusCode::InvalidArg,
                                 "json: interval must be an object");
          }
          Interval iv;
          const JValue* s = ij.find("start");
          const JValue* e = ij.find("end");
          if (s == nullptr || s->type != JType::Number) {
            return Status::error(StatusCode::InvalidArg,
                                 "json: interval.start must be a number");
          }
          if (e == nullptr || e->type != JType::Number) {
            return Status::error(StatusCode::InvalidArg,
                                 "json: interval.end must be a number");
          }
          iv.start = s->num;
          iv.end = e->num;
          if (const JValue* lab = ij.find("label"); lab != nullptr) {
            if (lab->type != JType::String) {
              return Status::error(StatusCode::InvalidArg,
                                   "json: interval.label must be a string");
            }
            iv.label = lab->str;
          }
          if (const JValue* meta = ij.find("meta"); meta != nullptr) {
            if (meta->type != JType::Object) {
              return Status::error(StatusCode::InvalidArg,
                                   "json: interval.meta must be an object");
            }
            for (const auto& kv : meta->obj) {
              if (kv.second.type != JType::String) {
                return Status::error(
                    StatusCode::InvalidArg,
                    "json: interval.meta values must be strings");
              }
              iv.meta[kv.first] = kv.second.str;
            }
          }
          // add_interval enforces sorted order + rejects malformed times.
          // (The tier itself is added below, before these are inserted.)
          pending_intervals.push_back(std::move(iv));
        }
      }
      // add_tier rejects empty/duplicate names; insert intervals after.
      if (Status st = built.add_tier(std::move(tier)); !st.ok()) {
        return Status::error(st.code(), "json: " + st.message());
      }
      for (Interval& piv : pending_intervals) {
        if (Status st = built.add_interval(tname, std::move(piv)); !st.ok()) {
          return Status::error(st.code(),
                               "json: tier \"" + tname + "\": " + st.message());
        }
      }
      pending_intervals.clear();
    }
  }

  doc = std::move(built);
  return Status::OK();
}

}  // namespace annotation
}  // namespace oa