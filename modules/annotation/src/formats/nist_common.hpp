#pragma once

// Internal helpers shared by the RTTM/CTM readers and writers. NOT a
// public header — nothing outside modules/annotation/src includes this.

#include <oa/annotation/types.hpp>
#include <oa/core/status.hpp>

#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace oa {
namespace annotation {
namespace nist {

/// Basename of a path, or `fallback` when the path is empty.
inline std::string basename_or(const std::string& path,
                               const std::string& fallback) {
  if (path.empty()) {
    return fallback;
  }
  const std::size_t slash = path.find_last_of("/\\");
  return (slash == std::string::npos) ? path : path.substr(slash + 1);
}

/// Deterministic number formatting shared with the JSON/TextGrid writers.
inline std::string number(double v) {
  std::ostringstream ss;
  ss << std::setprecision(15) << v;
  return ss.str();
}

/// Splits a line on whitespace runs (CTM/RTTM field splitting).
inline std::vector<std::string> split_ws(const std::string& line) {
  std::vector<std::string> out;
  std::istringstream ss(line);
  std::string field;
  while (ss >> field) {
    out.push_back(field);
  }
  return out;
}

/// Flattens internal whitespace runs to '_' so a label survives the
/// single-token field constraint of RTTM uniqueids / CTM tokens.
inline std::string flatten(const std::string& in) {
  std::string out;
  out.reserve(in.size());
  bool in_space = false;
  for (const char c : in) {
    const bool sp = (c == ' ' || c == '\t' || c == '\n' || c == '\r');
    if (sp) {
      if (!in_space && !out.empty()) {
        out += '_';
      }
      in_space = sp;
      continue;
    }
    in_space = false;
    out += c;
  }
  return out;
}

/// Parses a non-negative finite time token.
inline bool parse_time(const std::string& tok, double& out) {
  if (tok.empty()) {
    return false;
  }
  char* endp = nullptr;
  const double v = std::strtod(tok.c_str(), &endp);
  if (endp != tok.c_str() + tok.size()) {
    return false;
  }
  if (!std::isfinite(v) || v < 0.0) {  // NaN, ±inf, or negative
    return false;
  }
  out = v;
  return true;
}

}  // namespace nist
}  // namespace annotation
}  // namespace oa