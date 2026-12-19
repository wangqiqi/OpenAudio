#pragma once

#include <oa/core/core.hpp>
#include <oa/features/features.hpp>

#include <string>

namespace oa {
namespace highgui {

/// Blocking/non-blocking playback via audioio (headless devices soft-skip).
Status play(const AudioBuffer& buffer, bool block = true);

/// Waveform rendering contract, shared with oa::gui's WaveformView
/// (review-2026-12.md P2): the palette is aligned — this envelope color is
/// RGB(60,110,210), the same value as gui colors::blue. The envelope
/// algorithms stay deliberately different per rendering context: here a
/// mono mix peaks at ±0.45×height with ±full-scale reference lines;
/// WaveformView scales per-column peaks to height/2−1, no reference lines.
/// One palette, two documented envelope conventions — see
/// modules/gui/include/oa/gui/waveform_view.hpp.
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
