#pragma once

// Shared PPM writer for the gui samples: the gui module has no built-in
// surface encoder, and the --out paths (player, annotator) carried
// byte-identical copies until they were collected here
// (review-2026-12.md P2). Lives outside sample_utils.hpp so that
// non-gui samples keep including the latter without linking gui.

#include <oa/gui/gui.hpp>

#include <cstdint>
#include <cstdio>
#include <string>

namespace oa {
namespace samples {

/// Writes `s` as a binary PPM (P6, RGB). False when the file cannot be
/// opened.
inline bool write_ppm(const std::string& path, const gui::RasterSurface& s) {
  std::FILE* f = std::fopen(path.c_str(), "wb");
  if (f == nullptr) return false;
  std::fprintf(f, "P6\n%d %d\n255\n", s.width(), s.height());
  const std::uint8_t* px = s.data();
  const std::size_t n = static_cast<std::size_t>(s.width()) * s.height();
  for (std::size_t i = 0; i < n; ++i) {
    const std::uint8_t rgb[3] = {px[i * 4 + 0], px[i * 4 + 1], px[i * 4 + 2]};
    std::fwrite(rgb, 1, 3, f);
  }
  std::fclose(f);
  return true;
}

}  // namespace samples
}  // namespace oa
