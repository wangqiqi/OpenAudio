#pragma once

#include <oa/core/core.hpp>
#include <oa/features/features.hpp>

#include <string>

namespace oa {
namespace highgui {

/// Blocking/non-blocking playback via audioio (stub until audioio is implemented).
Status play(const AudioBuffer& buffer, bool block = true);

Image renderWaveform(const AudioBuffer& buffer, Size size);
/// Amplitude spectrogram on a dB scale (80 dB below peak mapped to the colormap floor).
Image renderSpectrogram(const Spectrogram& spec, Size size);
/// Mel spectrogram rendered linearly (input is expected to be log-compressed already).
Image renderMel(const Spectrogram& mel, Size size);

Status imshow(const std::string& win, const Image& image);
int waitKey(int delay_ms);

/// Headless-friendly: write PNG or PPM, both in-tree (no 3rdparty).
Status imwrite(const std::string& path, const Image& image);

}  // namespace highgui
}  // namespace oa
