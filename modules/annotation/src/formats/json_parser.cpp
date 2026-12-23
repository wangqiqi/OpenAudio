// Minimal JSON parser implementation (TASK-328 split out of formats/json.cpp).
// Pure structural move: append_utf8 / hex_digit and the JParser method bodies
// are byte-for-byte the code that used to live in the json.cpp anonymous
// namespace; pinned by oa_test_annotation_json.

#include "json_parser.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace oa {
namespace annotation {
namespace {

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

}  // namespace

JParser::JParser(std::string s) : s_(std::move(s)) {}

Status JParser::parse(JValue& out) {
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

Status JParser::err(const std::string& msg) const {
  return Status::error(StatusCode::InvalidArg,
                       "json: " + msg + " at offset " +
                       std::to_string(pos_));
}

void JParser::skip_ws() {
  while (pos_ < s_.size()) {
    const char c = s_[pos_];
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
      ++pos_;
    } else {
      break;
    }
  }
}

bool JParser::consume_literal(const char* lit) {
  const std::size_t n = std::strlen(lit);
  if (s_.compare(pos_, n, lit) == 0) {
    pos_ += n;
    return true;
  }
  return false;
}

Status JParser::parse_value(JValue& out, int depth) {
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

Status JParser::parse_object(JValue& out, int depth) {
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

Status JParser::parse_array(JValue& out, int depth) {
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

Status JParser::parse_string(std::string& out) {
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

Status JParser::parse_number(JValue& out) {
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

}  // namespace annotation
}  // namespace oa