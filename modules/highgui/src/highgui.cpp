#include <oa/highgui/highgui.hpp>

#include "x11_window.hpp"
#include <oa/audioio/audioio.hpp>

#include "atomic_file.hpp"
#include "png_writer.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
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

Image render_matrix(const Spectrogram& spec, Size size, bool db_scale) {
  if (size.width <= 0 || size.height <= 0 || spec.n_frames <= 0 || spec.n_bins <= 0) {
    // Same empty state as renderWaveform — black-vs-dark-gray divergence
    // made the two renderers look like different applications
    // (review-2026-12.md P2, low-cost pass).
    Image empty(std::max(1, size.width), std::max(1, size.height), 3);
    empty.fill(20, 20, 24);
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
  static constexpr float kDbEps = 1e-10f;  // -200 dB floor for log10()
  static constexpr float kDbRange = 80.f;  // dynamic range below the peak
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
  // file survives a crash or full disk mid-write (internal/atomic_file.hpp).
  std::string bytes = "P6\n" + std::to_string(image.width()) + " " +
                      std::to_string(image.height()) + "\n255\n";
  const std::size_t pixels =
      static_cast<std::size_t>(image.width()) * image.height() * 3;
  bytes.reserve(bytes.size() + pixels);
  bytes.append(reinterpret_cast<const char*>(image.data()), pixels);
  return internal::atomic_write_bytes(path, bytes.data(), bytes.size(),
                                      "imwrite");
}

}  // namespace highgui
}  // namespace oa
