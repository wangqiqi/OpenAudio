#include "png_writer.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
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

std::uint32_t adler32(const std::uint8_t* data, std::size_t n) {
  std::uint32_t a = 1;
  std::uint32_t b = 0;
  for (std::size_t i = 0; i < n; ++i) {
    a = (a + data[i]) % 65521u;
    b = (b + a) % 65521u;
  }
  return (b << 16) | a;
}

void push_u32be(std::vector<std::uint8_t>& out, std::uint32_t v) {
  out.push_back(static_cast<std::uint8_t>(v >> 24));
  out.push_back(static_cast<std::uint8_t>(v >> 16));
  out.push_back(static_cast<std::uint8_t>(v >> 8));
  out.push_back(static_cast<std::uint8_t>(v));
}

/// Wraps `raw` in a zlib stream that uses only stored (uncompressed)
/// deflate blocks — trivial to emit, decodable by every zlib consumer.
std::vector<std::uint8_t> zlib_stored(const std::vector<std::uint8_t>& raw) {
  std::vector<std::uint8_t> out;
  out.push_back(0x78);  // CMF: deflate, 32K window
  out.push_back(0x01);  // FLG: check bits make (CMF*256+FLG) % 31 == 0
  std::size_t off = 0;
  if (raw.empty()) {  // one empty final stored block
    const std::uint8_t block[5] = {0x01, 0x00, 0x00, 0xFF, 0xFF};
    out.insert(out.end(), block, block + 5);
  }
  while (off < raw.size()) {
    const std::size_t chunk = std::min<std::size_t>(65535u, raw.size() - off);
    const std::uint16_t len = static_cast<std::uint16_t>(chunk);
    out.push_back(off + chunk >= raw.size() ? 0x01u : 0x00u);  // BFINAL | BTYPE=00
    out.push_back(static_cast<std::uint8_t>(len & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(len >> 8));
    out.push_back(static_cast<std::uint8_t>(~len & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((~len >> 8) & 0xFFu));
    out.insert(out.end(), raw.begin() + static_cast<std::ptrdiff_t>(off),
               raw.begin() + static_cast<std::ptrdiff_t>(off + chunk));
    off += chunk;
  }
  push_u32be(out, adler32(raw.data(), raw.size()));
  return out;
}

void append_chunk(std::vector<std::uint8_t>& out, const char type[4],
                  const std::vector<std::uint8_t>& data) {
  push_u32be(out, static_cast<std::uint32_t>(data.size()));
  const std::size_t type_pos = out.size();
  out.push_back(static_cast<std::uint8_t>(type[0]));
  out.push_back(static_cast<std::uint8_t>(type[1]));
  out.push_back(static_cast<std::uint8_t>(type[2]));
  out.push_back(static_cast<std::uint8_t>(type[3]));
  out.insert(out.end(), data.begin(), data.end());
  push_u32be(out, crc32(out.data() + type_pos, data.size() + 4));
}

}  // namespace

Status write_png_rgb8(const std::string& path, const std::uint8_t* rgb, int width, int height) {
  if (rgb == nullptr || width <= 0 || height <= 0) {
    return Status::error(StatusCode::InvalidArg, "png: bad image");
  }

  // Filtered scanlines: filter byte 0 (None) per row, RGB triplets after.
  std::vector<std::uint8_t> raw;
  raw.reserve(static_cast<std::size_t>(height) * (static_cast<std::size_t>(width) * 3 + 1));
  const std::size_t stride = static_cast<std::size_t>(width) * 3;
  for (int y = 0; y < height; ++y) {
    raw.push_back(0u);
    raw.insert(raw.end(), rgb + static_cast<std::size_t>(y) * stride,
               rgb + static_cast<std::size_t>(y + 1) * stride);
  }

  std::vector<std::uint8_t> ihdr;
  push_u32be(ihdr, static_cast<std::uint32_t>(width));
  push_u32be(ihdr, static_cast<std::uint32_t>(height));
  ihdr.push_back(8);  // bit depth
  ihdr.push_back(2);  // color type: truecolor RGB
  ihdr.push_back(0);  // compression: deflate
  ihdr.push_back(0);  // filter method 0
  ihdr.push_back(0);  // no interlace

  std::vector<std::uint8_t> out(kPngSignature.begin(), kPngSignature.end());
  append_chunk(out, "IHDR", ihdr);
  append_chunk(out, "IDAT", zlib_stored(raw));
  append_chunk(out, "IEND", {});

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
