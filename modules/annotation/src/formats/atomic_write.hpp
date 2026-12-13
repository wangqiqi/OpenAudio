// Internal helper: atomic file replacement for annotation persistence.
//
// Writing a user's annotation file directly with ofstream truncates the
// target the moment the stream opens — a crash or full disk mid-write
// destroys the previous content. Instead we write "<path>.tmp", flush,
// close, then std::rename() over the target (atomic on POSIX and on the
// Windows CRT, which replaces an existing destination). On any failure the
// tmp file is removed and the original file is untouched.
//
// Internal header — not installed, not part of the public API.

#pragma once

#include <oa/core/status.hpp>

#include <cstdio>
#include <fstream>
#include <string>

namespace oa {
namespace annotation {
namespace internal {

// `what` prefixes the error message (e.g. "save_json") to keep the existing
// public error strings stable.
inline Status atomic_write_text(const std::string& path,
                                const std::string& content,
                                const std::string& what) {
  const std::string tmp = path + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) {
      return Status::error(StatusCode::IoError,
                           what + ": cannot open '" + path + "'");
    }
    out << content;
    out.flush();
    if (!out) {
      std::remove(tmp.c_str());
      return Status::error(StatusCode::IoError,
                           what + ": write failed for '" + path + "'");
    }
  }  // flush + close before the rename
  if (std::rename(tmp.c_str(), path.c_str()) != 0) {
    std::remove(tmp.c_str());
    return Status::error(StatusCode::IoError,
                         what + ": cannot replace '" + path + "'");
  }
  return Status::OK();
}

}  // namespace internal
}  // namespace annotation
}  // namespace oa