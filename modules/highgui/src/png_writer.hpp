#pragma once

// Internal 8-bit RGB PNG writer — fully in-tree, no third-party code.
// Each image is encoded under two whole-image filter strategies (every row
// as is, or each row under its smallest-sum filter) and the smaller stream
// is kept; the deflate stage (`deflate.cpp`) is a real LZ77 + dynamic
// Huffman encoder, so the files are about as small as zlib's default level
// makes them.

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
