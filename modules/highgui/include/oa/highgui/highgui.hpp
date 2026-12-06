#pragma once

#include <oa/core/core.hpp>
#include <oa/features/features.hpp>

#include <string>

namespace oa {
namespace highgui {

/// Blocking/non-blocking playback via audioio (stub until audioio is implemented).
Status play(const AudioBuffer& buffer, bool block = true);

Image renderWaveform(const AudioBuffer& buffer, Size size);
Image renderSpectrogram(const Spectrogram& spec, Size size);
Image renderMel(const Spectrogram& mel, Size size);

Status imshow(const std::string& win, const Image& image);
int waitKey(int delay_ms);

/// Headless-friendly: write PPM (no 3rdparty). PNG via stb can be added later.
Status imwrite(const std::string& path, const Image& image);

}  // namespace highgui
}  // namespace oa
