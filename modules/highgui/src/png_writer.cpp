#include "png_writer.hpp"

#include "deflate.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace oa {
namespace highgui {
namespace internal {
namespace {

constexpr std::array<std::uint8_t, 8> kPngSignature = {0x89, 0x50, 0x4E, 0x47,
                                                       0x0D, 0x0A, 0x1A, 0x0A};

const std::array<std::uint32_t, 256>& crc_table() {
  static const std::array<std::uint32_t, 256> table = [] {
    std::array<std::uint32_t, 256> t{};
    for (std::uint32_t i = 0; i < 256; ++i) {
      std::uint32_t c = i;
      for (int k = 0; k < 8; ++k) {
        c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
      }
      t[i] = c;
    }
    return t;
  }();
  return table;
}

std::uint32_t crc32(const std::uint8_t* data, std::size_t n) {
  const auto& table = crc_table();
  std::uint32_t crc = 0xFFFFFFFFu;
  for (std::size_t i = 0; i < n; ++i) {
    crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
  }
  return crc ^ 0xFFFFFFFFu;
}

void push_u32be(std::vector<std::uint8_t>& out, std::uint32_t v) {
  out.push_back(static_cast<std::uint8_t>(v >> 24));
  out.push_back(static_cast<std::uint8_t>(v >> 16));
  out.push_back(static_cast<std::uint8_t>(v >> 8));
  out.push_back(static_cast<std::uint8_t>(v));
}

void append_chunk(std::vector<std::uint8_t>& out, const char type[4], const std::uint8_t* data,
                  std::size_t n) {
  push_u32be(out, static_cast<std::uint32_t>(n));
  const std::size_t type_pos = out.size();
  out.push_back(static_cast<std::uint8_t>(type[0]));
  out.push_back(static_cast<std::uint8_t>(type[1]));
  out.push_back(static_cast<std::uint8_t>(type[2]));
  out.push_back(static_cast<std::uint8_t>(type[3]));
  out.insert(out.end(), data, data + n);
  push_u32be(out, crc32(out.data() + type_pos, n + 4));
}

constexpr std::size_t kBpp = 3;  // truecolor: bytes per pixel

// Paeth predictor (filter 4): whichever of a, b, c is closest to a + b - c.
inline std::uint8_t paeth(std::uint8_t a, std::uint8_t b, std::uint8_t c) {
  const int p = a + b - c;
  const int pa = std::abs(p - a);
  const int pb = std::abs(p - b);
  const int pc = std::abs(p - c);
  return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

/// Writes `cur` to `out` under `filter` (filter byte, then the scanline) and
/// returns the sum of absolute differences: the usual "smaller is better"
/// reading of a filtered row.
std::uint64_t filter_row(int filter, const std::uint8_t* cur, const std::uint8_t* prev,
                         std::size_t stride, std::uint8_t* out) {
  out[0] = static_cast<std::uint8_t>(filter);
  std::uint64_t sum = 0;
  for (std::size_t i = 0; i < stride; ++i) {
    const int a = i >= kBpp ? cur[i - kBpp] : 0;  // left
    const int b = prev[i];                        // above
    const int c = i >= kBpp ? prev[i - kBpp] : 0;  // upper left
    const int predicted = filter == 0   ? 0
                          : filter == 1 ? a
                          : filter == 2 ? b
                          : filter == 3 ? (a + b) / 2
                                        : paeth(static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b),
                                                static_cast<std::uint8_t>(c));
    const std::uint8_t v = static_cast<std::uint8_t>(cur[i] - predicted);
    out[1 + i] = v;
    sum += static_cast<std::uint64_t>(std::abs(static_cast<int>(static_cast<signed char>(v))));
  }
  return sum;
}

// The two ways of filtering a whole image that are worth encoding.
enum class FilterStrategy {
  kAsIs,    // every scanline as is
  kMinSum,  // each scanline under the filter with the smallest sum of differences
};

/// The zlib stream of all scanlines under `strategy`.
std::vector<std::uint8_t> compress_scanlines(const std::uint8_t* rgb, int width, int height,
                                             FilterStrategy strategy) {
  const std::size_t stride = static_cast<std::size_t>(width) * kBpp;
  std::vector<std::uint8_t> prev(stride, 0);
  std::vector<std::uint8_t> row(stride + 1);
  std::vector<std::uint8_t> best_row(row.size());
  Deflater z;
  for (int y = 0; y < height; ++y) {
    const std::uint8_t* const cur = rgb + static_cast<std::size_t>(y) * stride;
    std::uint64_t best_row_sum = 0;
    if (strategy == FilterStrategy::kAsIs) {
      row[0] = 0;
      std::memcpy(row.data() + 1, cur, stride);
    } else {
      for (int f = 0; f < 5; ++f) {
        const std::uint64_t sum = filter_row(f, cur, prev.data(), stride, row.data());
        if (f == 0 || sum < best_row_sum) {
          best_row_sum = sum;
          best_row.swap(row);
        }
      }
      best_row.swap(row);  // the winner back into `row`
    }
    z.append(row.data(), row.size());
    std::memcpy(prev.data(), cur, stride);
  }
  return z.finish();
}

}  // namespace

Status write_png_rgb8(const std::string& path, const std::uint8_t* rgb, int width, int height) {
  if (rgb == nullptr || width <= 0 || height <= 0) {
    return Status::error(StatusCode::InvalidArg, "png: bad image");
  }
  std::vector<std::uint8_t> ihdr;
  push_u32be(ihdr, static_cast<std::uint32_t>(width));
  push_u32be(ihdr, static_cast<std::uint32_t>(height));
  ihdr.push_back(8);  // bit depth
  ihdr.push_back(2);  // color type: truecolor RGB
  ihdr.push_back(0);  // compression: deflate
  ihdr.push_back(0);  // filter method 0
  ihdr.push_back(0);  // no interlace

  // Which kind of redundancy pays off is a property of the whole image, and
  // of a scanline's neighbours: a row that repeats the row above is cheap
  // unfiltered only where the row above is unfiltered too (colormap images
  // are the common case: what the compressor rewards there is repetition,
  // which the residual filters destroy while making the bytes small). So
  // the image is encoded both ways — as is, and with each row under its
  // smallest-sum filter — and the smaller result is kept.
  std::vector<std::uint8_t> idat = compress_scanlines(rgb, width, height, FilterStrategy::kAsIs);
  std::vector<std::uint8_t> adaptive =
      compress_scanlines(rgb, width, height, FilterStrategy::kMinSum);
  if (adaptive.size() < idat.size()) {
    idat = std::move(adaptive);
  }

  std::vector<std::uint8_t> out(kPngSignature.begin(), kPngSignature.end());
  append_chunk(out, "IHDR", ihdr.data(), ihdr.size());
  // The stream may span any number of IDAT chunks; 1 MiB each keeps a single
  // chunk small enough for readers that stream.
  constexpr std::size_t kIdatChunk = std::size_t{1} << 20;
  for (std::size_t off = 0; off < idat.size(); off += kIdatChunk) {
    append_chunk(out, "IDAT", idat.data() + off, std::min(kIdatChunk, idat.size() - off));
  }
  append_chunk(out, "IEND", nullptr, 0);

  std::ofstream ofs(path, std::ios::binary);
  if (!ofs) {
    return Status::error(StatusCode::IoError, "png: cannot open " + path);
  }
  ofs.write(reinterpret_cast<const char*>(out.data()),
            static_cast<std::streamsize>(out.size()));
  if (!ofs) {
    return Status::error(StatusCode::IoError, "png: write failed");
  }
  return Status::OK();
}

}  // namespace internal
}  // namespace highgui
}  // namespace oa
