#include <oa/highgui/highgui.hpp>

#include "x11_window.hpp"
#include <oa/audioio/audioio.hpp>

#include <oa_internal/atomic_write.hpp>
#include "png_writer.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

namespace oa {
namespace highgui {
namespace {

void colormap_turbo(float t, std::uint8_t& r, std::uint8_t& g, std::uint8_t& b) {
  t = std::max(0.f, std::min(1.f, t));
  // Simple dark-blue→blue→cyan→yellow→red ramp: the dark floor reads as
  // near-black under the dB scale, so silence doesn't flood the plot.
  if (t < 0.25f) {
    const float u = t / 0.25f;
    r = 0;
    g = static_cast<std::uint8_t>(60 * u);
    b = static_cast<std::uint8_t>(60 + 195 * u);
  } else if (t < 0.5f) {
    const float u = (t - 0.25f) / 0.25f;
    r = 0;
    g = static_cast<std::uint8_t>(60 + 195 * u);
    b = 255;
  } else if (t < 0.75f) {
    const float u = (t - 0.5f) / 0.25f;
    r = static_cast<std::uint8_t>(255 * u);
    g = 255;
    b = static_cast<std::uint8_t>(255 * (1.f - u));
  } else {
    const float u = (t - 0.75f) / 0.25f;
    r = 255;
    g = static_cast<std::uint8_t>(255 * (1.f - u));
    b = 0;
  }
}

// 256-level LUT of the ramp; rendering becomes a lookup instead of
// per-pixel branch + float ramp evaluation.
const std::uint8_t* turbo_lut() {
  static const std::vector<std::uint8_t> lut = [] {
    std::vector<std::uint8_t> t(256 * 3);
    for (int i = 0; i < 256; ++i) {
      colormap_turbo(static_cast<float>(i) / 255.f, t[i * 3 + 0], t[i * 3 + 1], t[i * 3 + 2]);
    }
    return t;
  }();
  return lut.data();
}

// Minimal 5x7 glyph subset for corner unit labels — the only text highgui
// draws ("0s 5s", "-80dB 0dB"). Glyph data mirrors oa::gui's font for the
// shared characters (one hand-authored table per the repo's no-third-party
// rule); kept private here because including oa/gui headers would invert
// the module layering (review-2026-12.md P2). One row byte per line,
// bit 0 = leftmost column — same encoding as gui's font.cpp.
struct LabelGlyph {
  char c;
  std::uint8_t rows[7];
};
constexpr LabelGlyph kLabelGlyphs[] = {
    {' ', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {'-', {0x00, 0x00, 0x00, 0x0E, 0x00, 0x00, 0x00}},
    {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}},
    {'1', {0x04, 0x06, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'2', {0x0E, 0x11, 0x10, 0x08, 0x04, 0x02, 0x1F}},
    {'3', {0x1F, 0x08, 0x04, 0x08, 0x10, 0x11, 0x0E}},
    {'4', {0x08, 0x0C, 0x0A, 0x12, 0x1F, 0x08, 0x08}},
    {'5', {0x1F, 0x10, 0x0F, 0x10, 0x10, 0x11, 0x0E}},
    {'6', {0x0E, 0x11, 0x10, 0x0F, 0x11, 0x11, 0x0E}},
    {'7', {0x1F, 0x10, 0x08, 0x04, 0x02, 0x02, 0x02}},
    {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
    {'9', {0x0E, 0x11, 0x11, 0x1E, 0x10, 0x11, 0x0E}},
    {'B', {0x0F, 0x11, 0x11, 0x0F, 0x11, 0x11, 0x0F}},
    {'d', {0x10, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x1E}},
    {'s', {0x00, 0x00, 0x0E, 0x10, 0x0E, 0x10, 0x0E}},
};

/// dB dynamic range below the peak for the amplitude-spectrogram colormap
/// (hoisted from render_matrix so the corner label can quote it).
static constexpr float kDbEps = 1e-10f;  // -200 dB floor for log10()
static constexpr float kDbRange = 80.f;  // dynamic range below the peak

/// Draw one line of label text: white core with a +1,+1 black shadow, so
/// it stays legible on the dark waveform backdrop and on bright colormap
/// areas alike. Clipped to the image; unknown characters advance without
/// painting (same contract as gui's font::draw).
void draw_unit_label(Image& img, std::string_view text, int x0, int y0) {
  auto put = [&img](int x, int y, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    if (x < 0 || y < 0 || x >= img.width() || y >= img.height()) return;
    std::uint8_t* p = img.data() + (static_cast<std::size_t>(y) * img.width() + x) * 3;
    p[0] = r;
    p[1] = g;
    p[2] = b;
  };
  // Shadow pass first: a later glyph's shadow must not overwrite an
  // earlier glyph's core pixels.
  for (int pass = 0; pass < 2; ++pass) {
    int x = x0;
    for (const char ch : text) {
      const LabelGlyph* g = nullptr;
      for (const auto& cand : kLabelGlyphs) {
        if (cand.c == ch) {
          g = &cand;
          break;
        }
      }
      if (g != nullptr) {
        for (int r = 0; r < 7; ++r) {
          for (int bit = 0; bit < 5; ++bit) {
            if (g->rows[r] & (1u << bit)) {
              if (pass == 0) {
                put(x + bit + 1, y0 + r + 1, 0, 0, 0);
              } else {
                put(x + bit, y0 + r, 255, 255, 255);
              }
            }
          }
        }
      }
      x += 6;
    }
  }
}

Image render_matrix(const Spectrogram& spec, Size size, bool db_scale) {
  // Unit label for the dB-scaled renderer, drawn in the empty state too
  // (review-2026-12.md P2): the colormap spans kDbRange dB below the peak
  // up to peak. renderMel is linear by contract (highgui.hpp) — no dB
  // claim, no label.
  char db_label[16];
  std::snprintf(db_label, sizeof(db_label), "-%ddB 0dB", static_cast<int>(kDbRange));
  if (size.width <= 0 || size.height <= 0 || spec.n_frames <= 0 || spec.n_bins <= 0) {
    // Same empty state as renderWaveform — black-vs-dark-gray divergence
    // made the two renderers look like different applications
    // (review-2026-12.md P2, low-cost pass).
    Image empty(std::max(1, size.width), std::max(1, size.height), 3);
    empty.fill(20, 20, 24);
    if (db_scale) {
      draw_unit_label(empty, db_label, 4, 4);
    }
    return empty;
  }
  Image img(size.width, size.height, 3);

  float vmin = spec.data[0];
  float vmax = spec.data[0];
  for (float v : spec.data) {
    vmin = std::min(vmin, v);
    vmax = std::max(vmax, v);
  }
  // Amplitude spectrograms need a dB scale: linear min-max mapping spends
  // nearly the whole colormap on the low-energy floor and hides harmonics.
  // Mel input usually arrives log-compressed already, so it stays linear.
  if (db_scale) {
    vmin = 20.f * std::log10(std::max(vmax, kDbEps)) - kDbRange;
    vmax = vmin + kDbRange;
  }
  const float denom = std::max(1e-6f, vmax - vmin);

  auto to_level = [&](float v) {
    if (db_scale) {
      v = 20.f * std::log10(std::max(v, kDbEps));
    }
    int level = static_cast<int>((v - vmin) / denom * 255.f);
    return std::min(std::max(level, 0), 255);
  };

  const std::uint8_t* lut = turbo_lut();
  for (int y = 0; y < size.height; ++y) {
    const int bin = (size.height - 1 - y) * spec.n_bins / size.height;
    for (int x = 0; x < size.width; ++x) {
      const int frame = x * spec.n_frames / size.width;
      const int level = to_level(spec.at(frame, std::min(bin, spec.n_bins - 1)));
      const std::size_t idx = static_cast<std::size_t>(y * size.width + x) * 3;
      img.data()[idx + 0] = lut[level * 3 + 0];
      img.data()[idx + 1] = lut[level * 3 + 1];
      img.data()[idx + 2] = lut[level * 3 + 2];
    }
  }
  if (db_scale) {
    draw_unit_label(img, db_label, 4, 4);
  }
  return img;
}

}  // namespace

Status play(const AudioBuffer& buffer, bool block) { return audioio::play(buffer, block); }

namespace {

// Waveform palette — pinned to oa::gui's WaveformView default
// (colors::blue = RGB(60,110,210)) so both waveform renderers read as one
// application (review-2026-12.md P2). highgui keeps its own constant:
// including oa/gui headers here would invert the module layering. The
// envelope algorithms themselves stay per-renderer by contract — see the
// renderWaveform declaration in include/oa/highgui/highgui.hpp.
constexpr std::uint8_t kWaveformColor[3] = {60, 110, 210};

}  // namespace

Image renderWaveform(const AudioBuffer& buffer, Size size) {
  if (size.width <= 0 || size.height <= 0) {
    size = Size{640, 200};
  }
  Image img(size.width, size.height, 3);
  img.fill(20, 20, 24);
  // Unit label, drawn in the empty state too (review-2026-12.md P2):
  // the time-axis endpoints of the view.
  char time_label[32];
  const int rate = buffer.sample_rate();
  const int dur_sec =
      rate > 0 ? static_cast<int>((buffer.num_frames() + rate / 2) / rate) : 0;
  std::snprintf(time_label, sizeof(time_label), "0s %ds", dur_sec);
  draw_unit_label(img, time_label, 4, 4);
  if (buffer.empty()) {
    return img;
  }

  // Mix to mono envelope
  const int ch = buffer.num_channels();
  const int n = buffer.num_frames();
  const int mid = size.height / 2;

  // ±full-scale reference lines where peaks land (peak * 0.45 * height):
  // a visual anchor for the amplitude scale, drawn under the envelope.
  // Text labels await an in-module font — highgui must not depend on
  // oa::gui's, which would invert the layering (review-2026-12.md P2).
  const int full = static_cast<int>(size.height * 0.45f);
  for (const int ry : {mid - full, mid + full}) {
    if (ry < 0 || ry >= size.height) {
      continue;
    }
    for (int x = 0; x < size.width; ++x) {
      std::uint8_t* px = img.data() + static_cast<std::size_t>(ry * size.width + x) * 3;
      px[0] = 64;
      px[1] = 64;
      px[2] = 72;
    }
  }

  for (int x = 0; x < size.width; ++x) {
    const int i0 = x * n / size.width;
    const int i1 = std::min(n, (x + 1) * n / size.width);
    float peak = 0.f;
    for (int i = i0; i < i1; ++i) {
      float s = 0.f;
      for (int c = 0; c < ch; ++c) {
        s += buffer.data()[i * ch + c];
      }
      s /= static_cast<float>(ch);
      peak = std::max(peak, std::fabs(s));
    }
    const int h = static_cast<int>(peak * (size.height * 0.45f));
    for (int dy = -h; dy <= h; ++dy) {
      const int y = mid + dy;
      if (y < 0 || y >= size.height) {
        continue;
      }
      const std::size_t idx = static_cast<std::size_t>(y * size.width + x) * 3;
      img.data()[idx + 0] = kWaveformColor[0];
      img.data()[idx + 1] = kWaveformColor[1];
      img.data()[idx + 2] = kWaveformColor[2];
    }
  }
  return img;
}

Image renderSpectrogram(const Spectrogram& spec, Size size) {
  if (size.width <= 0 || size.height <= 0) {
    size = Size{640, 360};
  }
  return render_matrix(spec, size, /*db_scale=*/true);
}

Image renderMel(const Spectrogram& mel, Size size) {
  if (size.width <= 0 || size.height <= 0) {
    size = Size{640, 360};
  }
  return render_matrix(mel, size, /*db_scale=*/false);
}

Status imshow(const std::string& win, const Image& image) {
  return internal::x11_show(win, image);
}

int waitKey(int delay_ms) { return internal::x11_wait_key(delay_ms); }

Status imwrite(const std::string& path, const Image& image) {
  if (image.empty() || image.channels() < 3) {
    return Status::error(StatusCode::InvalidArg, "imwrite: empty/non-RGB image");
  }
  // .png -> in-tree PNG writer (deflate-compressed); anything else keeps the
  // portable binary PPM (P6) path.
  std::string ext = path;
  const auto dot = ext.find_last_of('.');
  ext = dot == std::string::npos ? std::string() : ext.substr(dot);
  for (auto& c : ext) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  if (ext == ".png") {
    return internal::write_png_rgb8(path, image.data(), image.width(), image.height());
  }
  // Write binary PPM (P6) — portable, no deps. Atomic replace: the previous
  // file survives a crash or full disk mid-write
  // (internal/oa_internal/atomic_write.hpp).
  std::string bytes = "P6\n" + std::to_string(image.width()) + " " +
                      std::to_string(image.height()) + "\n255\n";
  const std::size_t pixels =
      static_cast<std::size_t>(image.width()) * image.height() * 3;
  bytes.reserve(bytes.size() + pixels);
  bytes.append(reinterpret_cast<const char*>(image.data()), pixels);
  return oa::internal::atomic_write_bytes(path, bytes.data(), bytes.size(),
                                          "imwrite");
}

}  // namespace highgui
}  // namespace oa
