#pragma once

// Internal 8-bit RGB PNG writer — fully in-tree, no third-party code.
// Uses zlib "stored" (BTYPE=00) deflate blocks, i.e. no compression: the
// files are standard PNGs any reader can decode, just larger than what a
// compressor would produce. Compression can be swapped in later without
// touching the container logic.

#include <oa/core/core.hpp>

#include <cstddef>
#include <cstdint>

namespace oa {
namespace highgui {
namespace internal {

Status write_png_rgb8(const std::string& path, const std::uint8_t* rgb, int width, int height);

}  // namespace internal
}  // namespace highgui
}  // namespace oa
