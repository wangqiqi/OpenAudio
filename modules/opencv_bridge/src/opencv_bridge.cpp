#include <oa/opencv_bridge/opencv_bridge.hpp>

#include <opencv2/imgproc.hpp>

#include <cstring>
#include <stdexcept>

namespace oa {
namespace opencv_bridge {
namespace {

cv::Mat ensure_float2d(const cv::Mat& mat) {
  cv::Mat f;
  if (mat.type() == CV_32FC1) {
    f = mat;
  } else {
    mat.convertTo(f, CV_32FC1);
  }
  if (!f.isContinuous()) {
    f = f.clone();
  }
  return f;
}

}  // namespace

cv::Mat image_to_mat(const Image& image, bool rgb_to_bgr) {
  if (image.empty()) {
    return {};
  }
  const int ch = image.channels();
  if (ch != 1 && ch != 3) {
    throw std::invalid_argument("opencv_bridge::image_to_mat: channels must be 1 or 3");
  }
  cv::Mat mat(image.height(), image.width(), ch == 1 ? CV_8UC1 : CV_8UC3);
  std::memcpy(mat.data, image.data(),
              static_cast<std::size_t>(image.width()) * image.height() * ch);
  if (rgb_to_bgr && ch == 3) {
    cv::Mat bgr;
    cv::cvtColor(mat, bgr, cv::COLOR_RGB2BGR);
    return bgr;
  }
  return mat;
}

Image mat_to_image(const cv::Mat& mat, bool bgr_to_rgb) {
  if (mat.empty()) {
    return {};
  }
  cv::Mat src = mat;
  if (src.depth() != CV_8U) {
    src.convertTo(src, CV_8U);
  }
  if (src.channels() == 4) {
    cv::Mat bgr;
    cv::cvtColor(src, bgr, cv::COLOR_BGRA2BGR);
    src = bgr;
  }
  if (src.channels() != 1 && src.channels() != 3) {
    throw std::invalid_argument("opencv_bridge::mat_to_image: channels must be 1 or 3");
  }
  if (!src.isContinuous()) {
    src = src.clone();
  }

  Image out(src.cols, src.rows, src.channels());
  if (bgr_to_rgb && src.channels() == 3) {
    cv::Mat rgb;
    cv::cvtColor(src, rgb, cv::COLOR_BGR2RGB);
    std::memcpy(out.data(), rgb.data, rgb.total() * rgb.elemSize());
  } else {
    std::memcpy(out.data(), src.data, src.total() * src.elemSize());
  }
  return out;
}

cv::Mat spectrogram_to_mat(const Spectrogram& spec, bool copy) {
  if (spec.n_frames <= 0 || spec.n_bins <= 0 || spec.data.empty()) {
    return {};
  }
  cv::Mat mat(spec.n_frames, spec.n_bins, CV_32FC1, const_cast<float*>(spec.ptr()));
  return copy ? mat.clone() : mat;
}

cv::Mat audio_to_mat(const AudioBuffer& buffer, bool copy) {
  if (buffer.empty()) {
    return {};
  }
  cv::Mat mat(buffer.num_frames(), buffer.num_channels(), CV_32FC1,
              const_cast<float*>(buffer.data()));
  return copy ? mat.clone() : mat;
}

AudioBuffer mat_to_audio(const cv::Mat& mat, int sample_rate) {
  if (mat.empty() || sample_rate <= 0) {
    throw std::invalid_argument("opencv_bridge::mat_to_audio: bad input");
  }
  cv::Mat f = ensure_float2d(mat);
  const int frames = f.rows;
  const int channels = f.cols;
  AudioBuffer buf(frames, AudioFormat{sample_rate, channels});
  std::memcpy(buf.data(), f.ptr<float>(),
              static_cast<std::size_t>(frames) * channels * sizeof(float));
  return buf;
}

}  // namespace opencv_bridge
}  // namespace oa
