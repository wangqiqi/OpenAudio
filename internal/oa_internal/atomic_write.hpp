// Shared internal helper: atomic file replacement (tmp + flush + rename).
//
// Writing a file directly with ofstream truncates the target the moment the
// stream opens — a crash or full disk mid-write destroys the previous
// content. Instead we write "<path>.tmp", flush, close, then std::rename()
// over the target (atomic on POSIX and on the Windows CRT, which replaces an
// existing destination). On any failure the tmp file is removed and the
// original file is untouched.
//
// Internal header — not installed, not part of the public API. Modules
// consume it through a PRIVATE target_include_directories on the repo-root
// `internal/` tree; it must never surface in modules/*/include/oa/**.
//
// The typed entries below keep the historical per-module semantics:
//   - atomic_write_text  — annotation persistence (quoted-path messages)
//   - atomic_write_bytes — highgui image output (unquoted-path messages)
// Other callers with different message wording or stream flags use
// atomic_write_with() directly and pass their own messages/openmode.

#pragma once

#include <oa/core/status.hpp>

#include <cstddef>
#include <cstdio>
#include <fstream>
#include <ios>
#include <ostream>
#include <string>

namespace oa {
namespace internal {

// Phase error messages, pre-built by the caller so each module keeps its
// historical wording (they differ: quoted paths, static strings, ...).
struct AtomicWriteMessages {
  std::string cannot_open;    // tmp file could not be opened
  std::string write_failed;   // flush/close reported a failure
  std::string cannot_replace; // rename over the target failed
};

// Core: write "<path>.tmp" through `write_body(std::ostream&)`, flush,
// close, then rename over the target; remove the tmp file on any failure.
template <class WriteBody>
inline Status atomic_write_with(const std::string& path,
                                std::ios::openmode openmode,
                                const AtomicWriteMessages& messages,
                                WriteBody&& write_body) {
  const std::string tmp = path + ".tmp";
  {
    std::ofstream out(tmp, openmode);
    if (!out) {
      return Status::error(StatusCode::IoError, messages.cannot_open);
    }
    write_body(out);
    out.flush();
    if (!out) {
      std::remove(tmp.c_str());
      return Status::error(StatusCode::IoError, messages.write_failed);
    }
  }  // flush + close before the rename
  if (std::rename(tmp.c_str(), path.c_str()) != 0) {
    std::remove(tmp.c_str());
    return Status::error(StatusCode::IoError, messages.cannot_replace);
  }
  return Status::OK();
}

// Text entry — annotation semantics: binary|trunc, `what`-prefixed
// quoted-path messages (e.g. "save_json: cannot open '<path>'").
inline Status atomic_write_text(const std::string& path,
                                const std::string& content,
                                const std::string& what) {
  return atomic_write_with(
      path, std::ios::binary | std::ios::trunc,
      AtomicWriteMessages{what + ": cannot open '" + path + "'",
                          what + ": write failed for '" + path + "'",
                          what + ": cannot replace '" + path + "'"},
      [&content](std::ostream& out) { out << content; });
}

// Bytes entry — highgui semantics: binary|trunc, `what`-prefixed
// unquoted-path messages (e.g. "imwrite: cannot replace <path>").
inline Status atomic_write_bytes(const std::string& path, const void* data,
                                 std::size_t size, const std::string& what) {
  return atomic_write_with(
      path, std::ios::binary | std::ios::trunc,
      AtomicWriteMessages{what + ": cannot open " + path,
                          what + ": write failed",
                          what + ": cannot replace " + path},
      [data, size](std::ostream& out) {
        out.write(reinterpret_cast<const char*>(data),
                  static_cast<std::streamsize>(size));
      });
}

}  // namespace internal
}  // namespace oa