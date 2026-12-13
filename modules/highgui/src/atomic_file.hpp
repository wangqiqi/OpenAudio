// Internal helper: atomic file replacement for highgui image output.
//
// Writing "<path>.tmp", flushing, closing, then std::rename() over the target
// keeps a previously saved image intact if a crash or full disk interrupts
// the write. On failure the tmp file is removed and the original is untouched.
//
// Internal header — not installed, not part of the public API.

#pragma once

#include <oa/core/status.hpp>

#include <cstdio>
#include <fstream>
#include <string>

namespace oa {
namespace highgui {
namespace internal {

// `what` prefixes the error message (e.g. "imwrite", "png") to keep the
// existing public error strings stable.
inline Status atomic_write_bytes(const std::string& path, const void* data,
                                 std::size_t size, const std::string& what) {
  const std::string tmp = path + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) {
      return Status::error(StatusCode::IoError, what + ": cannot open " + path);
    }
    out.write(reinterpret_cast<const char*>(data),
              static_cast<std::streamsize>(size));
    out.flush();
    if (!out) {
      std::remove(tmp.c_str());
      return Status::error(StatusCode::IoError, what + ": write failed");
    }
  }
  if (std::rename(tmp.c_str(), path.c_str()) != 0) {
    std::remove(tmp.c_str());
    return Status::error(StatusCode::IoError,
                         what + ": cannot replace " + path);
  }
  return Status::OK();
}

}  // namespace internal
}  // namespace highgui
}  // namespace oa