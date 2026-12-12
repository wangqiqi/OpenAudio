#include "png_writer.hpp"

#include "deflate.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <unordered_map>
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

// The two PNG forms the writer emits: truecolor RGB, or one palette index
// per pixel (bit depth 8 keeps the compressor exactly as it is).
constexpr int kRgbBpp = 3;
constexpr int kIndexBpp = 1;
constexpr std::size_t kPaletteMax = 256;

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
                         std::size_t stride, std::size_t bpp, std::uint8_t* out) {
  out[0] = static_cast<std::uint8_t>(filter);
  std::uint64_t sum = 0;
  for (std::size_t i = 0; i < stride; ++i) {
    const int a = i >= bpp ? cur[i - bpp] : 0;    // left
    const int b = prev[i];                        // above
    const int c = i >= bpp ? prev[i - bpp] : 0;   // upper left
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
std::vector<std::uint8_t> compress_scanlines(const std::uint8_t* pixels, int width, int height,
                                             int bpp, FilterStrategy strategy) {
  const std::size_t stride =
      static_cast<std::size_t>(width) * static_cast<std::size_t>(bpp);
  const std::size_t bpp_size = static_cast<std::size_t>(bpp);
  std::vector<std::uint8_t> prev(stride, 0);
  std::vector<std::uint8_t> row(stride + 1);
  std::vector<std::uint8_t> best_row(row.size());
  Deflater z;
  for (int y = 0; y < height; ++y) {
    const std::uint8_t* const cur = pixels + static_cast<std::size_t>(y) * stride;
    std::uint64_t best_row_sum = 0;
    if (strategy == FilterStrategy::kAsIs) {
      row[0] = 0;
      std::memcpy(row.data() + 1, cur, stride);
    } else {
      for (int f = 0; f < 5; ++f) {
        const std::uint64_t sum =
            filter_row(f, cur, prev.data(), stride, bpp_size, row.data());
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

/// Collects distinct RGB triples in first-seen order and writes one index per
/// pixel. Returns false as soon as a 257th colour appears: the image then has
/// no 8-bit palette and the caller keeps the truecolor stream.
bool build_palette(const std::uint8_t* rgb, int width, int height,
                   std::vector<std::uint8_t>* palette, std::vector<std::uint8_t>* indices) {
  std::unordered_map<std::uint32_t, std::uint8_t> seen;
  seen.reserve(kPaletteMax + 1);
  palette->clear();
  indices->clear();
  const std::size_t pixels = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
  indices->reserve(pixels);
  for (std::size_t i = 0; i < pixels; ++i) {
    const std::uint8_t* p = rgb + i * kRgbBpp;
    const std::uint32_t key = (static_cast<std::uint32_t>(p[0]) << 16) |
                              (static_cast<std::uint32_t>(p[1]) << 8) |
                              static_cast<std::uint32_t>(p[2]);
    const auto it = seen.find(key);
    if (it == seen.end()) {
      if (seen.size() == kPaletteMax) {
        return false;
      }
      const std::uint8_t index = static_cast<std::uint8_t>(seen.size());
      seen.emplace(key, index);
      palette->push_back(p[0]);
      palette->push_back(p[1]);
      palette->push_back(p[2]);
      indices->push_back(index);
    } else {
      indices->push_back(it->second);
    }
  }
  return true;
}

}  // namespace

Status write_png_rgb8(const std::string& path, const std::uint8_t* rgb, int width, int height) {
  if (rgb == nullptr || width <= 0 || height <= 0) {
    return Status::error(StatusCode::InvalidArg, "png: bad image");
  }
  // Which kind of redundancy pays off is a property of the whole image, and
  // of a scanline's neighbours: a row that repeats the row above is cheap
  // unfiltered only where the row above is unfiltered too (colormap images
  // are the common case: what the compressor rewards there is repetition,
  // which the residual filters destroy while making the bytes small). So
  // the image is encoded both ways — as is, and with each row under its
  // smallest-sum filter — and the smaller result is kept.
  std::vector<std::uint8_t> idat =
      compress_scanlines(rgb, width, height, kRgbBpp, FilterStrategy::kAsIs);
  std::vector<std::uint8_t> adaptive =
      compress_scanlines(rgb, width, height, kRgbBpp, FilterStrategy::kMinSum);
  if (adaptive.size() < idat.size()) {
    idat = std::move(adaptive);
  }

  // Colormap output (the spectrogram/mel renderers) has a few hundred colours
  // at most; one index byte per pixel is a third of the truecolor payload.
  // The palette costs a PLTE chunk (12 bytes of framing + 3 per entry) and
  // can compress worse, so the truecolor stream stays unless the indexed one
  // is actually smaller.
  std::vector<std::uint8_t> palette;
  std::vector<std::uint8_t> indices;
  bool palette_image =
      build_palette(rgb, width, height, &palette, &indices);
  if (palette_image) {
    std::vector<std::uint8_t> pal_idat =
        compress_scanlines(indices.data(), width, height, kIndexBpp, FilterStrategy::kAsIs);
    std::vector<std::uint8_t> pal_adaptive =
        compress_scanlines(indices.data(), width, height, kIndexBpp, FilterStrategy::kMinSum);
    if (pal_adaptive.size() < pal_idat.size()) {
      pal_idat = std::move(pal_adaptive);
    }
    if (pal_idat.size() + 12 + palette.size() < idat.size()) {
      idat = std::move(pal_idat);
    } else {
      palette_image = false;
    }
  }

  std::vector<std::uint8_t> ihdr;
  push_u32be(ihdr, static_cast<std::uint32_t>(width));
  push_u32be(ihdr, static_cast<std::uint32_t>(height));
  ihdr.push_back(8);                                // bit depth
  ihdr.push_back(palette_image ? 3 : 2);            // color type: palette / truecolor
  ihdr.push_back(0);                                // compression: deflate
  ihdr.push_back(0);                                // filter method 0
  ihdr.push_back(0);                                // no interlace

  std::vector<std::uint8_t> out(kPngSignature.begin(), kPngSignature.end());
  append_chunk(out, "IHDR", ihdr.data(), ihdr.size());
  if (palette_image) {
    append_chunk(out, "PLTE", palette.data(), palette.size());
  }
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
