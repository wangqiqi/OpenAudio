#include <oa/dsp/dsp.hpp>
#include <oa/features/features.hpp>
#include <oa/highgui/highgui.hpp>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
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

// Independent PNG/zlib parsing (stored blocks only) — cross-checks the
// writer's container, CRCs and pixel payload without third-party code.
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

  oa::features::MelOptions mel_opt;
  mel_opt.n_fft = 256;
  mel_opt.hop_length = 128;
  mel_opt.n_mels = 40;
  auto mel = oa::features::melSpectrogram(buf, mel_opt);
  CHECK(mel.ok());

  auto img = oa::highgui::renderMel(*mel, oa::Size{200, 80});
  CHECK(img.width() == 200);
  CHECK(img.height() == 80);

  const char* path = "oa_test_mel.ppm";
  auto st = oa::highgui::imwrite(path, img);
  CHECK(st.ok());
  std::remove(path);

  // PNG roundtrip: write, then independently parse chunks / CRCs / stored
  // deflate blocks and compare pixels against the source Image.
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
    const char* png_path = "oa_test_mel.png";
    CHECK(oa::highgui::imwrite(png_path, src).ok());

    const std::vector<std::uint8_t> data = read_file(png_path);
    CHECK(data.size() > 57);
    static const std::uint8_t kSig[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    CHECK(std::memcmp(data.data(), kSig, 8) == 0);

    std::size_t pos = 8;
    int w = 0;
    int h = 0;
    bool have_iend = false;
    std::vector<std::uint8_t> idat;
    while (pos + 12 <= data.size()) {
      const std::uint32_t len = read_be32(&data[pos]);
      const std::uint8_t* type = &data[pos + 4];
      const std::uint8_t* payload = &data[pos + 8];
      CHECK(read_be32(&data[pos + 8 + len]) == test_crc32(type, len + 4));
      if (std::memcmp(type, "IHDR", 4) == 0) {
        CHECK(len == 13);
        w = static_cast<int>(read_be32(payload));
        h = static_cast<int>(read_be32(payload + 4));
        CHECK(payload[8] == 8 && payload[9] == 2);  // 8-bit truecolor
        CHECK(w == src.width() && h == src.height());
      } else if (std::memcmp(type, "IDAT", 4) == 0) {
        idat.insert(idat.end(), payload, payload + len);
      } else if (std::memcmp(type, "IEND", 4) == 0) {
        have_iend = true;
        CHECK(len == 0);
      }
      pos += 12 + len;
    }
    CHECK(have_iend && pos == data.size() && !idat.empty());

    // Decode the zlib stream (stored blocks only) into scanlines.
    std::size_t i = 2;  // skip CMF/FLG
    std::vector<std::uint8_t> raw;
    for (;;) {
      CHECK(i + 5 <= idat.size());
      const std::uint8_t hdr = idat[i++];
      CHECK((hdr & 0x06) == 0);  // BTYPE == 00 (stored)
      const std::uint16_t len =
          static_cast<std::uint16_t>(idat[i] | (idat[i + 1] << 8));
      const std::uint16_t nlen =
          static_cast<std::uint16_t>(idat[i + 2] | (idat[i + 3] << 8));
      i += 4;
      CHECK((len ^ 0xFFFF) == nlen);
      CHECK(i + len <= idat.size());
      raw.insert(raw.end(), idat.begin() + static_cast<std::ptrdiff_t>(i),
                 idat.begin() + static_cast<std::ptrdiff_t>(i + len));
      i += len;
      if (hdr & 0x01) {
        break;
      }
    }
    CHECK(i + 4 == idat.size());  // trailing adler32

    CHECK(raw.size() == static_cast<std::size_t>(h) * (w * 3 + 1));
    for (int y = 0; y < h; ++y) {
      const std::size_t off = static_cast<std::size_t>(y) * (w * 3 + 1);
      CHECK(raw[off] == 0);  // filter type None
      for (int x = 0; x < w * 3; ++x) {
        const std::size_t idx = static_cast<std::size_t>(y) * (w * 3) + x;
        CHECK(raw[off + 1 + x] == src.data()[idx]);
      }
    }
    std::remove(png_path);
  }

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_highgui OK\n";
  return 0;
}
