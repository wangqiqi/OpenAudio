#pragma once

// Module-private minimal JSON value + parser (TASK-328 split out of
// formats/json.cpp). Not installed and not part of the public ABI: include
// from a module .cpp only. Hand-rolled minimal JSON parser (no third-party
// deps — AGENTS hard rule 1); only the subset the schema needs is supported.

#include <oa/core/status.hpp>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace oa {
namespace annotation {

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

class JParser {
 public:
  explicit JParser(std::string s);

  Status parse(JValue& out);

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

  Status err(const std::string& msg) const;
  void skip_ws();
  bool consume_literal(const char* lit);
  Status parse_value(JValue& out, int depth);
  Status parse_object(JValue& out, int depth);
  Status parse_array(JValue& out, int depth);
  Status parse_string(std::string& out);
  Status parse_number(JValue& out);
};

}  // namespace annotation
}  // namespace oa