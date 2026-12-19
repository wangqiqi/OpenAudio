#include <oa/dsp/dsp.hpp>
#include <oa/features/features.hpp>
#include <oa/highgui/highgui.hpp>

// The PNG writer's compressor is internal to the module; this test drives it
// directly for the properties a PNG cannot show.
#include "../../modules/highgui/src/deflate.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

static int g_failures = 0;
#define CHECK(cond)                                                                          \
  do {                                                                                       \
    if (!(cond)) {                                                                           \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #cond << std::endl;      \
      ++g_failures;                                                                          \
    }                                                                                        \
  } while (0)

namespace {

// Independent PNG/zlib decoding — cross-checks the writer's container, CRCs
// and pixel payload without third-party code (the reader is further down).
std::uint32_t test_crc32(const std::uint8_t* d, std::size_t n) {
  std::uint32_t c = 0xFFFFFFFFu;
  for (std::size_t i = 0; i < n; ++i) {
    c ^= d[i];
    for (int k = 0; k < 8; ++k) {
      c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
    }
  }
  return c ^ 0xFFFFFFFFu;
}

std::uint32_t read_be32(const std::uint8_t* p) {
  return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
         (static_cast<std::uint32_t>(p[2]) << 8) | p[3];
}

std::vector<std::uint8_t> read_file(const char* path) {
  FILE* f = std::fopen(path, "rb");
  std::vector<std::uint8_t> data;
  if (!f) {
    return data;
  }
  std::uint8_t buf[4096];
  std::size_t n;
  while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
    data.insert(data.end(), buf, buf + n);
  }
  std::fclose(f);
  return data;
}

// --- An independent PNG reader: chunks and CRCs, a full inflate (RFC 1950 /
// RFC 1951) and the scanline filters. It shares no code with the writer, so
// an agreement between the two is evidence about the file, not about one
// implementation.

std::uint32_t test_adler32(const std::vector<std::uint8_t>& d) {
  std::uint32_t a = 1;
  std::uint32_t b = 0;
  for (std::uint8_t v : d) {
    a = (a + v) % 65521u;
    b = (b + a) % 65521u;
  }
  return (b << 16) | a;
}

struct BitReader {  // deflate packs bits LSB first within each byte
  const std::uint8_t* data;
  std::size_t bits;
  std::size_t pos = 0;

  std::uint32_t get(int n) {
    std::uint32_t v = 0;
    for (int k = 0; k < n; ++k) {
      CHECK(pos < bits);
      if (pos >= bits) {  // past the end: keep the caller's loops finite
        pos += static_cast<std::size_t>(n - k);
        return v;
      }
      v |= static_cast<std::uint32_t>((data[pos >> 3] >> (pos & 7)) & 1u) << k;
      ++pos;
    }
    return v;
  }
  bool over() const { return pos > bits; }
  void align() { pos = (pos + 7) & ~std::size_t{7}; }
};

struct TestHuff {  // canonical Huffman code, looked up by (length, code)
  std::vector<std::int32_t> lut = std::vector<std::int32_t>(std::size_t{16} << 15, -1);

  void build(const std::vector<std::uint8_t>& len) {
    int count[16] = {};
    for (std::uint8_t l : len) {
      ++count[l];
    }
    count[0] = 0;
    std::uint32_t next[16] = {};
    std::uint32_t code = 0;
    for (int bits = 1; bits <= 15; ++bits) {
      code = (code + static_cast<std::uint32_t>(count[bits - 1])) << 1;
      next[bits] = code;
    }
    for (std::size_t s = 0; s < len.size(); ++s) {
      if (len[s] != 0) {
        lut[(static_cast<std::size_t>(len[s]) << 15) | next[len[s]]++] = static_cast<std::int32_t>(s);
      }
    }
  }
  int decode(BitReader& br) const {
    std::uint32_t code = 0;
    for (int l = 1; l <= 15; ++l) {
      code = (code << 1) | br.get(1);
      const std::int32_t s = lut[(static_cast<std::size_t>(l) << 15) | code];
      if (s >= 0) {
        return s;
      }
    }
    CHECK(false);  // not a code of this alphabet
    return -1;
  }
};

constexpr std::uint16_t kLenBase[29] = {3,  4,  5,  6,  7,  8,  9,  10,  11,  13,  15,  17,  19,  23, 27,
                                        31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::uint8_t kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                        2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr std::uint16_t kDistBase[30] = {1,   2,   3,   4,    5,    7,    9,    13,   17,   25,
                                         33,  49,  65,  97,   129,  193,  257,  385,  513,  769,
                                         1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr std::uint8_t kDistExtra[30] = {0, 0, 0,  0,  1,  1,  2,  2,  3,  3,  4,  4,  5,  5,  6,
                                         6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
constexpr std::uint8_t kClOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

std::vector<std::uint8_t> test_inflate(const std::vector<std::uint8_t>& z) {
  CHECK(z.size() >= 6);
  if (z.size() < 6) {
    return {};
  }
  CHECK(((static_cast<std::uint32_t>(z[0]) << 8) | z[1]) % 31 == 0);  // zlib header check bits
  CHECK((z[0] & 0x0F) == 8);                                          // deflate
  BitReader br{z.data() + 2, (z.size() - 6) * 8};
  std::vector<std::uint8_t> out;
  bool final = false;
  do {
    final = br.get(1) != 0;
    const std::uint32_t type = br.get(2);
    CHECK(type == 0 || type == 2);  // stored or dynamic Huffman: what the writer emits
    if (type == 0) {
      br.align();
      const std::uint32_t len = br.get(16);
      const std::uint32_t nlen = br.get(16);
      CHECK(len == (~nlen & 0xFFFFu));
      for (std::uint32_t i = 0; i < len; ++i) {
        out.push_back(static_cast<std::uint8_t>(br.get(8)));
      }
    } else if (type == 2) {
      const std::uint32_t hlit = br.get(5) + 257;
      const std::uint32_t hdist = br.get(5) + 1;
      const std::uint32_t hclen = br.get(4) + 4;
      std::vector<std::uint8_t> cl(19, 0);
      for (std::uint32_t i = 0; i < hclen; ++i) {
        cl[kClOrder[i]] = static_cast<std::uint8_t>(br.get(3));
      }
      TestHuff clh;
      clh.build(cl);
      std::vector<std::uint8_t> lens;
      while (lens.size() < hlit + hdist && !br.over()) {
        const int s = clh.decode(br);
        if (s < 16) {
          lens.push_back(static_cast<std::uint8_t>(s));
        } else if (s == 16) {  // the previous length again, 3-6 times
          CHECK(!lens.empty());
          lens.insert(lens.end(), br.get(2) + 3u, lens.empty() ? 0 : lens.back());
        } else {  // zeros, 3-10 (17) or 11-138 (18) times
          lens.insert(lens.end(), s == 17 ? br.get(3) + 3u : br.get(7) + 11u, 0);
        }
      }
      CHECK(lens.size() == hlit + hdist);
      if (lens.size() != hlit + hdist) {
        return out;
      }
      TestHuff lit;
      TestHuff dist;
      lit.build(std::vector<std::uint8_t>(lens.begin(), lens.begin() + hlit));
      dist.build(std::vector<std::uint8_t>(lens.begin() + hlit, lens.end()));
      for (;;) {
        const int s = lit.decode(br);
        if (s == 256 || br.over()) {
          break;
        }
        if (s < 256) {
          out.push_back(static_cast<std::uint8_t>(s));
          continue;
        }
        CHECK(s <= 285);
        const std::uint32_t len = kLenBase[s - 257] + br.get(kLenExtra[s - 257]);
        const int ds = dist.decode(br);
        CHECK(ds <= 29);
        const std::uint32_t d = kDistBase[ds <= 29 ? ds : 0] + br.get(kDistExtra[ds <= 29 ? ds : 0]);
        CHECK(d >= 1 && d <= out.size());  // no reference before the start of the output
        for (std::uint32_t i = 0; i < len; ++i) {
          out.push_back(out[out.size() - d]);
        }
      }
    }
  } while (!final && !br.over());
  br.align();
  CHECK(br.pos == br.bits);  // nothing between the last block and the Adler-32
  CHECK(test_adler32(out) == read_be32(z.data() + z.size() - 4));
  return out;
}

// Undoes the scanline filters of an 8-bit image (`bpp` bytes per pixel) and
// returns the unfiltered bytes.
std::vector<std::uint8_t> unfilter_rows(const std::vector<std::uint8_t>& raw, int width, int height,
                                        int bpp) {
  const std::size_t stride =
      static_cast<std::size_t>(width) * static_cast<std::size_t>(bpp);
  const std::size_t bpp_size = static_cast<std::size_t>(bpp);
  const std::size_t expected = (stride + 1) * static_cast<std::size_t>(height);
  CHECK(raw.size() == expected);
  if (raw.size() != expected) {
    return {};
  }
  std::vector<std::uint8_t> pixels(stride * static_cast<std::size_t>(height));
  std::vector<std::uint8_t> prev(stride, 0);
  std::vector<std::uint8_t> cur(stride, 0);
  for (int y = 0; y < height; ++y) {
    const std::uint8_t* const in = raw.data() + static_cast<std::size_t>(y) * (stride + 1);
    const int filter = in[0];
    CHECK(filter <= 4);
    for (std::size_t i = 0; i < stride; ++i) {
      const int a = i >= bpp_size ? cur[i - bpp_size] : 0;
      const int b = prev[i];
      const int c = i >= bpp_size ? prev[i - bpp_size] : 0;
      const int p = a + b - c;
      const int pa = std::abs(p - a);
      const int pb = std::abs(p - b);
      const int pc = std::abs(p - c);
      const int paeth = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
      const int predictor = filter == 0 ? 0 : filter == 1 ? a : filter == 2 ? b : filter == 3 ? (a + b) / 2 : paeth;
      cur[i] = static_cast<std::uint8_t>(in[1 + i] + predictor);
    }
    std::memcpy(pixels.data() + static_cast<std::size_t>(y) * stride, cur.data(), stride);
    prev.swap(cur);
  }
  return pixels;
}

void check_truecolor(const std::vector<std::uint8_t>& raw, const oa::Image& src) {
  const std::vector<std::uint8_t> pixels =
      unfilter_rows(raw, src.width(), src.height(), 3);
  const std::size_t n = static_cast<std::size_t>(src.width()) * src.height() * 3;
  CHECK(pixels.size() == n);
  if (pixels.size() != n) {
    return;
  }
  for (std::size_t i = 0; i < n; ++i) {
    CHECK(pixels[i] == src.data()[i]);
  }
}

void check_indexed(const std::vector<std::uint8_t>& raw, const oa::Image& src,
                   const std::vector<std::uint8_t>& palette) {
  const std::vector<std::uint8_t> idx = unfilter_rows(raw, src.width(), src.height(), 1);
  const std::size_t n = static_cast<std::size_t>(src.width()) * src.height();
  CHECK(idx.size() == n);
  if (idx.size() != n) {
    return;
  }
  CHECK(!palette.empty() && palette.size() % 3 == 0 && palette.size() / 3 <= 256);
  for (std::size_t i = 0; i < n; ++i) {
    const std::size_t e = static_cast<std::size_t>(idx[i]) * 3;
    CHECK(e + 2 < palette.size());
    if (e + 2 >= palette.size()) {
      return;
    }
    for (int c = 0; c < 3; ++c) {
      CHECK(palette[e + c] == src.data()[i * 3 + c]);
    }
  }
}

// Reads the file back and returns the filtered scanlines.
std::vector<std::uint8_t> decode_png(const char* path, const oa::Image& src) {
  const std::vector<std::uint8_t> data = read_file(path);
  CHECK(data.size() > 57);
  static const std::uint8_t kSig[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
  CHECK(data.size() >= 8 && std::memcmp(data.data(), kSig, 8) == 0);

  std::size_t pos = 8;
  int w = 0;
  int h = 0;
  int color_type = -1;
  bool have_iend = false;
  std::vector<std::uint8_t> idat;
  std::vector<std::uint8_t> palette;
  while (pos + 12 <= data.size()) {
    const std::uint32_t len = read_be32(&data[pos]);
    const std::uint8_t* type = &data[pos + 4];
    const std::uint8_t* payload = &data[pos + 8];
    CHECK(read_be32(&data[pos + 8 + len]) == test_crc32(type, len + 4));
    if (std::memcmp(type, "IHDR", 4) == 0) {
      CHECK(len == 13);
      w = static_cast<int>(read_be32(payload));
      h = static_cast<int>(read_be32(payload + 4));
      color_type = payload[9];
      CHECK(payload[8] == 8);                     // 8-bit samples
      CHECK(color_type == 2 || color_type == 3);  // truecolor or palette
      CHECK(w == src.width() && h == src.height());
    } else if (std::memcmp(type, "PLTE", 4) == 0) {
      palette.assign(payload, payload + len);
    } else if (std::memcmp(type, "IDAT", 4) == 0) {
      idat.insert(idat.end(), payload, payload + len);
    } else if (std::memcmp(type, "IEND", 4) == 0) {
      have_iend = true;
      CHECK(len == 0);
    }
    pos += 12 + len;
  }
  CHECK(have_iend && pos == data.size() && !idat.empty());
  std::vector<std::uint8_t> raw = test_inflate(idat);
  if (color_type == 3) {
    check_indexed(raw, src, palette);
  } else {
    check_truecolor(raw, src);
  }
  return raw;
}

/// Color type from IHDR: 2 = truecolor, 3 = palette (8-bit samples).
int png_color_type(const char* path) {
  const std::vector<std::uint8_t> data = read_file(path);
  if (data.size() < 26) {
    return -1;
  }
  return static_cast<int>(data[25]);
}

// Writes `img`, reads it back through the independent decoder and returns
// the file size in bytes.
std::size_t png_roundtrip(const std::string& path, const oa::Image& img) {
  CHECK(oa::highgui::imwrite(path.c_str(), img).ok());
  decode_png(path.c_str(), img);
  return read_file(path.c_str()).size();
}

// Deterministic pseudo-random bytes for the "nothing to compress" case.
struct Lcg {
  std::uint32_t state;
  std::uint8_t next() {
    state = state * 1664525u + 1013904223u;
    return static_cast<std::uint8_t>(state >> 24);
  }
};

}  // namespace

int main() {
  constexpr int sr = 16000;
  oa::AudioBuffer buf(sr / 4, oa::AudioFormat{sr, 1});
  for (int i = 0; i < buf.num_frames(); ++i) {
    buf.data()[i] = 0.4f * std::sin(2.f * 3.14159265f * 440.f * i / sr);
  }

  auto wave = oa::highgui::renderWaveform(buf, oa::Size{320, 100});
  CHECK(wave.width() == 320);
  CHECK(wave.height() == 100);
  CHECK(!wave.empty());

  // ±full-scale reference lines: with a 0.4-peak signal the envelope never
  // reaches them, so the dim-gray rows stay visible across the width (P2
  // low-cost pass).
  {
    const int mid = 50;
    const int full = static_cast<int>(100 * 0.45f);
    int gray = 0;
    for (int x = 0; x < 320; ++x) {
      const std::size_t o = static_cast<std::size_t>((mid + full) * 320 + x) * 3;
      if (wave.data()[o + 0] == 64 && wave.data()[o + 1] == 64 &&
          wave.data()[o + 2] == 72) {
        ++gray;
      }
    }
    CHECK(gray >= 300);
  }

  // Waveform palette: the envelope color matches oa::gui WaveformView's
  // default (colors::blue = RGB(60,110,210)) — one palette across the two
  // renderers (review-2026-12.md P2, contract comment on highgui.hpp).
  // With a 0.4-peak signal every column's envelope spans the midline row,
  // so all 320 mid-row pixels are the wave color.
  {
    int wave_col = 0;
    for (int x = 0; x < 320; ++x) {
      const std::size_t o = static_cast<std::size_t>(50 * 320 + x) * 3;
      if (wave.data()[o + 0] == 60 && wave.data()[o + 1] == 110 &&
          wave.data()[o + 2] == 210) {
        ++wave_col;
      }
    }
    CHECK(wave_col == 320);
  }

  oa::features::MelOptions mel_opt;
  mel_opt.n_fft = 256;
  mel_opt.hop_length = 128;
  mel_opt.n_mels = 40;
  auto mel = oa::features::melSpectrogram(buf, mel_opt);
  CHECK(mel.ok());

  auto img = oa::highgui::renderMel(*mel, oa::Size{200, 80});
  CHECK(img.width() == 200);
  CHECK(img.height() == 80);

  // Amplitude spectrogram takes the dB-scale path; sizes still honored.
  auto spec = oa::dsp::stft(buf);
  CHECK(spec.ok());
  auto spec_img = oa::highgui::renderSpectrogram(*spec, oa::Size{200, 80});
  CHECK(spec_img.width() == 200);
  CHECK(spec_img.height() == 80);
  CHECK(!spec_img.empty());

  // Empty spectrogram shares the waveform's dark-gray empty state, not
  // black (P2 unification).
  {
    auto empty_img = oa::highgui::renderSpectrogram(oa::Spectrogram{}, oa::Size{40, 30});
    CHECK(empty_img.data()[0] == 20 && empty_img.data()[1] == 20 &&
          empty_img.data()[2] == 24);
  }

  // Unit labels: every renderer paints a corner unit line, in the empty
  // state too (SPRINT-19 TASK-246, review-2026-12.md P2). Frozen probe:
  // top-left region, counting pure-white glyph pixels (plus the
  // pure-black shadow pixels on the flat empty backdrops). On these
  // inputs the probed corner carries no envelope / colormap-floor only,
  // so the counts can only come from the label.
  {
    auto count_color = [](const oa::Image& im, int max_x, std::uint8_t r,
                          std::uint8_t g, std::uint8_t b) {
      int n = 0;
      for (int y = 0; y < 12 && y < im.height(); ++y) {
        for (int x = 0; x < max_x && x < im.width(); ++x) {
          const std::size_t o = (static_cast<std::size_t>(y) * im.width() + x) * 3;
          if (im.data()[o] == r && im.data()[o + 1] == g && im.data()[o + 2] == b) {
            ++n;
          }
        }
      }
      return n;
    };
    // Waveform: time label "0s 0s" (the 0.25 s fixture rounds down) on
    // both states.
    auto wave_empty = oa::highgui::renderWaveform(oa::AudioBuffer{}, oa::Size{320, 100});
    CHECK(count_color(wave_empty, 36, 255, 255, 255) >= 15);
    CHECK(count_color(wave, 36, 255, 255, 255) >= 15);
    // Spectrogram: dB-span label on both states. renderMel is linear by
    // contract (highgui.hpp) and carries no label — pin its absence: on
    // this fixture the probed corner is colormap floor, never white.
    auto spec_empty = oa::highgui::renderSpectrogram(oa::Spectrogram{}, oa::Size{200, 80});
    CHECK(count_color(spec_empty, 60, 255, 255, 255) >= 40);
    CHECK(count_color(spec_empty, 60, 0, 0, 0) >= 30);
    CHECK(count_color(spec_img, 60, 255, 255, 255) >= 40);
    CHECK(count_color(img, 60, 255, 255, 255) == 0);
  }

  const char* path = "oa_test_mel.ppm";
  auto st = oa::highgui::imwrite(path, img);
  CHECK(st.ok());
  std::remove(path);

  // PNG roundtrip through the independent reader above: every chunk and
  // CRC, the deflate stream (stored and dynamic Huffman blocks) and the
  // scanline filters, byte for byte against the source image.
  {
    oa::Image src(23, 17, 3);
    for (int i = 0; i < src.height(); ++i) {
      for (int j = 0; j < src.width(); ++j) {
        src.data()[(static_cast<std::size_t>(i) * src.width() + j) * 3 + 0] =
            static_cast<std::uint8_t>((i * 7) & 0xFF);
        src.data()[(static_cast<std::size_t>(i) * src.width() + j) * 3 + 1] =
            static_cast<std::uint8_t>((j * 11) & 0xFF);
        src.data()[(static_cast<std::size_t>(i) * src.width() + j) * 3 + 2] =
            static_cast<std::uint8_t>(((i + j) * 5) & 0xFF);
      }
    }
    png_roundtrip("oa_test_mel.png", src);
    std::remove("oa_test_mel.png");
  }

  // What the compressor makes of different kinds of content. Sizes are
  // compared with the raw pixels (3 bytes each); the bounds are loose, the
  // point is that smooth and repetitive content shrinks by a large factor
  // while noise cannot grow the file.
  {
    const std::size_t raw = static_cast<std::size_t>(256) * 128 * 3;

    oa::Image gradient(256, 128, 3);  // smooth in both directions
    for (int y = 0; y < gradient.height(); ++y) {
      for (int x = 0; x < gradient.width(); ++x) {
        gradient.data()[(static_cast<std::size_t>(y) * gradient.width() + x) * 3 + 0] = static_cast<std::uint8_t>(x);
        gradient.data()[(static_cast<std::size_t>(y) * gradient.width() + x) * 3 + 1] = static_cast<std::uint8_t>(y);
        gradient.data()[(static_cast<std::size_t>(y) * gradient.width() + x) * 3 + 2] = static_cast<std::uint8_t>(x + y);
      }
    }
    const std::size_t gradient_png = png_roundtrip("oa_test_gradient.png", gradient);
    CHECK(gradient_png < raw / 3);

    oa::Image repeated(300, 100, 3);  // 20 distinct scanlines, five times each
    for (int y = 0; y < repeated.height(); ++y) {
      for (int x = 0; x < repeated.width(); ++x) {
        const int v = (x * (y % 20 + 1)) & 0xFF;
        repeated.data()[(static_cast<std::size_t>(y) * repeated.width() + x) * 3 + 0] = static_cast<std::uint8_t>(v);
        repeated.data()[(static_cast<std::size_t>(y) * repeated.width() + x) * 3 + 1] = static_cast<std::uint8_t>(3 * v);
        repeated.data()[(static_cast<std::size_t>(y) * repeated.width() + x) * 3 + 2] = static_cast<std::uint8_t>(255 - v);
      }
    }
    const std::size_t repeated_png = png_roundtrip("oa_test_repeated.png", repeated);
    CHECK(repeated_png < raw / 4);

    oa::Image flat(64, 64, 3);  // one color
    std::memset(flat.data(), 0x40, static_cast<std::size_t>(flat.width()) * flat.height() * 3);
    CHECK(png_roundtrip("oa_test_flat.png", flat) < 200);

    Lcg rng{12345u};
    oa::Image noise(160, 160, 3);  // nothing repeats: about as large as the pixels themselves
    for (std::size_t i = 0; i < static_cast<std::size_t>(noise.width()) * noise.height() * 3; ++i) {
      noise.data()[i] = rng.next();
    }
    const std::size_t noise_raw = static_cast<std::size_t>(noise.width()) * noise.height() * 3;
    CHECK(png_roundtrip("oa_test_noise.png", noise) < noise_raw + noise_raw / 100 + 256);

    oa::Image pixel(1, 1, 3);  // smallest image the format allows
    pixel.data()[0] = 1;
    pixel.data()[1] = 2;
    pixel.data()[2] = 3;
    CHECK(png_roundtrip("oa_test_pixel.png", pixel) < 80);

    oa::Image wide(3, 70000, 3);  // a single chunk spans more than one deflate block
    for (int y = 0; y < wide.height(); ++y) {
      for (int x = 0; x < 9; ++x) {
        wide.data()[static_cast<std::size_t>(y) * 9 + x] = static_cast<std::uint8_t>(y * 3 + x);
      }
    }
    CHECK(png_roundtrip("oa_test_wide.png", wide) < 70000u * 9 / 2);

    std::remove("oa_test_gradient.png");
    std::remove("oa_test_repeated.png");
    std::remove("oa_test_flat.png");
    std::remove("oa_test_noise.png");
    std::remove("oa_test_pixel.png");
    std::remove("oa_test_wide.png");
  }

  // Palette PNGs: content with at most 256 colours goes out as color type 3
  // with a PLTE chunk (one index byte per pixel); a 257th colour keeps the
  // truecolor path, and a tiny image stays truecolor when the PLTE chunk
  // would cost more than it saves.
  {
    oa::Image blocks(64, 64, 3);
    for (int y = 0; y < blocks.height(); ++y) {
      for (int x = 0; x < blocks.width(); ++x) {
        const int k = (x * 4 + y) % 8;
        const std::size_t o = (static_cast<std::size_t>(y) * blocks.width() + x) * 3;
        blocks.data()[o + 0] = static_cast<std::uint8_t>(k * 32);
        blocks.data()[o + 1] = static_cast<std::uint8_t>(255 - k * 30);
        blocks.data()[o + 2] = static_cast<std::uint8_t>(k * 16 + 7);
      }
    }
    CHECK(oa::highgui::imwrite("oa_test_palette.png", blocks).ok());
    CHECK(png_color_type("oa_test_palette.png") == 3);
    decode_png("oa_test_palette.png", blocks);
    const std::size_t palette_png = read_file("oa_test_palette.png").size();
    CHECK(palette_png < static_cast<std::size_t>(blocks.width()) * blocks.height());
    std::remove("oa_test_palette.png");

    Lcg rng{99u};
    oa::Image many(64, 64, 3);
    for (std::size_t i = 0; i < static_cast<std::size_t>(many.width()) * many.height() * 3; ++i) {
      many.data()[i] = rng.next();
    }
    CHECK(oa::highgui::imwrite("oa_test_manycolours.png", many).ok());
    CHECK(png_color_type("oa_test_manycolours.png") == 2);
    decode_png("oa_test_manycolours.png", many);
    std::remove("oa_test_manycolours.png");
  }

  // imshow/waitKey: with a display the X11 window path runs (and reuses the
  // window); without one the call reports NotImplemented instead of
  // crashing. CI is headless, so the window half is skipped there.
  {
    const char* display = std::getenv("DISPLAY");
    const std::string saved = display != nullptr ? display : "";
    if (display != nullptr) {
      unsetenv("DISPLAY");
      CHECK(oa::highgui::imshow("oa_test_headless", img).code() ==
            oa::StatusCode::NotImplemented);
      setenv("DISPLAY", saved.c_str(), 1);
      CHECK(oa::highgui::imshow("oa_test_window", img).ok());
      CHECK(oa::highgui::waitKey(20) == -1);  // timeout, nothing pressed
      CHECK(oa::highgui::imshow("oa_test_window", img).ok());  // reuse
      CHECK(oa::highgui::waitKey(5) == -1);
    } else {
      CHECK(oa::highgui::imshow("oa_test_window", img).code() ==
            oa::StatusCode::NotImplemented);
      CHECK(oa::highgui::waitKey(5) == -1);
    }
  }

  // The rendered mel spectrogram: a colormap image, where the per-row filter
  // choice matters more than for a gradient.
  {
    const char* png_path = "oa_test_mel_render.png";
    CHECK(oa::highgui::imwrite(png_path, img).ok());
    decode_png(png_path, img);
    const std::size_t png = read_file(png_path).size();
    CHECK(png < static_cast<std::size_t>(img.width()) * img.height() / 2);
    std::remove(png_path);
  }

  // The compressor itself: one input, fed in pieces of every size, must
  // give the stream of the whole input at once, and that stream must
  // decode. 300 KB is more than two blocks hold and nine times the match
  // window: pieces of every size end inside a block, and the window slides
  // at a different phase for each of them, with matches pending that reach
  // a whole window back.
  {
    std::vector<std::uint8_t> data;
    Lcg rng{777u};
    for (std::size_t i = 0; i < 300000; ++i) {
      if (i % 9000 < 600) {
        data.push_back(static_cast<std::uint8_t>(rng.next() & 7));  // bursts of noise
      } else if (i >= 1921 && i % 7 < 4) {
        data.push_back(data[i - 1921]);  // repeats one "scanline" back
      } else if (i >= 32768 && i % 13 < 3) {
        data.push_back(data[i - 32768]);  // ... and exactly one window back, the farthest a match reaches
      } else if (i >= 40000 && i % 11 < 2) {
        data.push_back(data[i - 40000]);  // ... and further back than the window reaches
      } else {
        data.push_back(static_cast<std::uint8_t>(i % 251));
      }
    }
    oa::highgui::internal::Deflater whole;
    whole.append(data.data(), data.size());
    const std::vector<std::uint8_t> reference = whole.finish();
    CHECK(test_inflate(reference) == data);
    CHECK(reference.size() < data.size() * 3 / 4);
    for (const std::size_t piece : {std::size_t{1}, std::size_t{3}, std::size_t{100}, std::size_t{1921},
                                    std::size_t{32768}, std::size_t{34578}, std::size_t{70000},
                                    std::size_t{150000}}) {
      oa::highgui::internal::Deflater z;
      for (std::size_t off = 0; off < data.size(); off += piece) {
        z.append(data.data() + off, std::min(piece, data.size() - off));
      }
      CHECK(z.finish() == reference);
    }
  }

  // No input at all still gives a stream that decodes to nothing.
  {
    oa::highgui::internal::Deflater z;
    const std::vector<std::uint8_t> empty = z.finish();
    CHECK(test_inflate(empty).empty());
  }

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_highgui OK\n";
  return 0;
}
