// JSON v2 format I/O for oa::annotation, plus the legacy v1 line-format
// compatibility reader. Hand-rolled minimal JSON parser/writer (no
// third-party deps — AGENTS hard rule 1); only the subset the schema
// needs is supported.

#include <oa/annotation/formats/json.hpp>

#include <oa_internal/atomic_write.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <utility>
#include <vector>

namespace oa {
namespace annotation {

namespace {

// ---------------------------------------------------------------------------
// Minimal JSON value + parser
// ---------------------------------------------------------------------------

enum class JType { Null, Bool, Number, String, Array, Object };

struct JValue {
  JType type = JType::Null;
  bool b = false;
  double num = 0.0;
  std::string str;
  std::vector<JValue> arr;
  std::vector<std::pair<std::string, JValue>> obj;  // order preserved

  const JValue* find(const std::string& key) const {
    for (const auto& kv : obj) {
      if (kv.first == key) {
        return &kv.second;
      }
    }
    return nullptr;
  }
};

void append_utf8(std::string& out, unsigned cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

int hex_digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

class JParser {
 public:
  explicit JParser(std::string s) : s_(std::move(s)) {}

  Status parse(JValue& out) {
    skip_ws();
    Status st = parse_value(out, 0);
    if (!st.ok()) {
      return st;
    }
    skip_ws();
    if (pos_ != s_.size()) {
      return err("trailing characters");
    }
    return Status::OK();
  }

 private:
  // parse_value / parse_object / parse_array are mutually recursive, so
  // document nesting maps directly onto the native stack; a malicious or
  // corrupt "(((((..."-style file ('[' * 200000) would otherwise overflow
  // it and crash the process. 256 is far above anything a real annotation
  // document nests (the v2 schema tops out around six levels), and well
  // below any stack (review-2026-12 FB-3).
  static constexpr int kMaxDepth = 256;

  std::string s_;
  std::size_t pos_ = 0;

  Status err(const std::string& msg) const {
    return Status::error(StatusCode::InvalidArg,
                         "json: " + msg + " at offset " +
                         std::to_string(pos_));
  }

  void skip_ws() {
    while (pos_ < s_.size()) {
      const char c = s_[pos_];
      if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
        ++pos_;
      } else {
        break;
      }
    }
  }

  bool consume_literal(const char* lit) {
    const std::size_t n = std::strlen(lit);
    if (s_.compare(pos_, n, lit) == 0) {
      pos_ += n;
      return true;
    }
    return false;
  }

  Status parse_value(JValue& out, int depth) {
    if (depth > kMaxDepth) {
      return err("maximum nesting depth exceeded");
    }
    if (pos_ >= s_.size()) {
      return err("unexpected end of input");
    }
    const char c = s_[pos_];
    switch (c) {
      case '{':
        return parse_object(out, depth);
      case '[':
        return parse_array(out, depth);
      case '"': {
        out.type = JType::String;
        return parse_string(out.str);
      }
      case 't':
        if (!consume_literal("true")) return err("invalid literal");
        out.type = JType::Bool;
        out.b = true;
        return Status::OK();
      case 'f':
        if (!consume_literal("false")) return err("invalid literal");
        out.type = JType::Bool;
        out.b = false;
        return Status::OK();
      case 'n':
        if (!consume_literal("null")) return err("invalid literal");
        out.type = JType::Null;
        return Status::OK();
      default:
        return parse_number(out);
    }
  }

  Status parse_object(JValue& out, int depth) {
    out.type = JType::Object;
    ++pos_;  // '{'
    skip_ws();
    if (pos_ < s_.size() && s_[pos_] == '}') {
      ++pos_;
      return Status::OK();
    }
    while (true) {
      skip_ws();
      if (pos_ >= s_.size() || s_[pos_] != '"') {
        return err("expected string key");
      }
      std::pair<std::string, JValue> kv;
      if (Status st = parse_string(kv.first); !st.ok()) {
        return st;
      }
      skip_ws();
      if (pos_ >= s_.size() || s_[pos_] != ':') {
        return err("expected ':'");
      }
      ++pos_;
      skip_ws();
      if (Status st = parse_value(kv.second, depth + 1); !st.ok()) {
        return st;
      }
      out.obj.push_back(std::move(kv));
      skip_ws();
      if (pos_ < s_.size() && s_[pos_] == ',') {
        ++pos_;
        continue;
      }
      if (pos_ < s_.size() && s_[pos_] == '}') {
        ++pos_;
        return Status::OK();
      }
      return err("expected ',' or '}'");
    }
  }

  Status parse_array(JValue& out, int depth) {
    out.type = JType::Array;
    ++pos_;  // '['
    skip_ws();
    if (pos_ < s_.size() && s_[pos_] == ']') {
      ++pos_;
      return Status::OK();
    }
    while (true) {
      skip_ws();
      JValue item;
      if (Status st = parse_value(item, depth + 1); !st.ok()) {
        return st;
      }
      out.arr.push_back(std::move(item));
      skip_ws();
      if (pos_ < s_.size() && s_[pos_] == ',') {
        ++pos_;
        continue;
      }
      if (pos_ < s_.size() && s_[pos_] == ']') {
        ++pos_;
        return Status::OK();
      }
      return err("expected ',' or ']'");
    }
  }

  Status parse_string(std::string& out) {
    out.clear();
    ++pos_;  // opening '"'
    while (true) {
      if (pos_ >= s_.size()) {
        return err("unterminated string");
      }
      const char c = s_[pos_++];
      if (c == '"') {
        return Status::OK();
      }
      if (static_cast<unsigned char>(c) < 0x20) {
        return err("control character in string");
      }
      if (c != '\\') {
        out += c;
        continue;
      }
      if (pos_ >= s_.size()) {
        return err("unterminated escape");
      }
      const char e = s_[pos_++];
      switch (e) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          unsigned cp = 0;
          for (int i = 0; i < 4; ++i) {
            if (pos_ >= s_.size()) {
              return err("truncated \\u escape");
            }
            const int d = hex_digit(s_[pos_++]);
            if (d < 0) {
              return err("invalid \\u escape");
            }
            cp = cp * 16 + static_cast<unsigned>(d);
          }
          if (cp >= 0xD800 && cp <= 0xDBFF) {
            // High surrogate: expect a low surrogate next.
            if (pos_ + 1 < s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
              pos_ += 2;
              unsigned lo = 0;
              bool ok = true;
              for (int i = 0; i < 4; ++i) {
                if (pos_ >= s_.size()) {
                  ok = false;
                  break;
                }
                const int d = hex_digit(s_[pos_++]);
                if (d < 0) {
                  ok = false;
                  break;
                }
                lo = lo * 16 + static_cast<unsigned>(d);
              }
              if (ok && lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
              } else {
                cp = 0xFFFD;  // lone/malformed surrogate
              }
            } else {
              cp = 0xFFFD;
            }
          } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            cp = 0xFFFD;  // lone low surrogate
          }
          append_utf8(out, cp);
          break;
        }
        default:
          return err("invalid escape character");
      }
    }
  }

  Status parse_number(JValue& out) {
    const std::size_t start = pos_;
    if (pos_ < s_.size() && (s_[pos_] == '-' || s_[pos_] == '+')) {
      ++pos_;
    }
    bool any = false;
    while (pos_ < s_.size()) {
      const char c = s_[pos_];
      if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' ||
          c == '-' || c == '+') {
        // '-'/'+' only legal after e/E; keep it permissive and let
        // strtod + the finite check sort it out.
        ++pos_;
        any = true;
      } else {
        break;
      }
    }
    if (!any || pos_ == start) {
      return err("invalid number");
    }
    const std::string tok = s_.substr(start, pos_ - start);
    char* endp = nullptr;
    const double v = std::strtod(tok.c_str(), &endp);
    if (endp == nullptr || *endp != '\0' || !std::isfinite(v)) {
      return err("invalid number '" + tok + "'");
    }
    out.type = JType::Number;
    out.num = v;
    return Status::OK();
  }
};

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