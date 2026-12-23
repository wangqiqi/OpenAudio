#pragma once

/**
 * Optional OpenCV interop — NOT part of the default ABI.
 *
 * Enable with: -DWITH_OPENCV=ON -DOPENAUDIO_BUILD_LIST=...,opencv_bridge
 *
 * This header intentionally includes OpenCV. Do not include it from other
 * public oa/** headers. Core types remain AudioBuffer / Spectrogram / Image.
 */

#include <oa/core/types.hpp>

#include <opencv2/core.hpp>

namespace oa {
namespace opencv_bridge {

/// RGB Image → cv::Mat (CV_8UC3). If `rgb_to_bgr`, converts to OpenCV BGR.
/// Throws std::invalid_argument on an unusable input (channel count other
/// than 1 or 3) — a documented carve-out, see docs/api-conventions.md.
cv::Mat image_to_mat(const Image& image, bool rgb_to_bgr = true);

/// cv::Mat (8U, 1 or 3 ch) → Image (RGB). If `bgr_to_rgb` and 3ch, swaps channels.
/// Throws std::invalid_argument on an unusable input (docs/api-conventions.md).
Image mat_to_image(const cv::Mat& mat, bool bgr_to_rgb = true);

/**
 * Spectrogram → CV_32FC1 Mat of shape [n_frames, n_bins].
 * `copy=true` (default) owns memory; `copy=false` wraps spec.ptr() (spec must outlive Mat).
 */
cv::Mat spectrogram_to_mat(const Spectrogram& spec, bool copy = true);

/**
 * AudioBuffer → CV_32F Mat [num_frames x num_channels] (one sample per column).
 * `copy=false` wraps buffer.data() (buffer must outlive Mat).
 */
cv::Mat audio_to_mat(const AudioBuffer& buffer, bool copy = true);

/**
 * Mat [frames x channels] CV_32F → AudioBuffer at `sample_rate`.
 * Accepts CV_32FC1 with cols==channels, or a continuous float buffer reshaped that way.
 * Throws std::invalid_argument on bad input (docs/api-conventions.md).
 */
AudioBuffer mat_to_audio(const cv::Mat& mat, int sample_rate);

}  // namespace opencv_bridge
}  // namespace oa
