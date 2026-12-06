#include <oa/opencv_bridge/opencv_bridge.hpp>

#include <cmath>
#include <iostream>

static int g_failures = 0;
#define CHECK(cond)                                                                          \
  do {                                                                                       \
    if (!(cond)) {                                                                           \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #cond << std::endl;      \
      ++g_failures;                                                                          \
    }                                                                                        \
  } while (0)

int main() {
  oa::Image img(32, 16, 3);
  img.fill(10, 20, 30);
  cv::Mat mat = oa::opencv_bridge::image_to_mat(img, /*rgb_to_bgr=*/true);
  CHECK(mat.cols == 32);
  CHECK(mat.rows == 16);
  CHECK(mat.type() == CV_8UC3);
  // BGR: blue=30, green=20, red=10
  CHECK(mat.at<cv::Vec3b>(0, 0)[0] == 30);
  CHECK(mat.at<cv::Vec3b>(0, 0)[2] == 10);

  oa::Image back = oa::opencv_bridge::mat_to_image(mat, /*bgr_to_rgb=*/true);
  CHECK(back.width() == 32);
  CHECK(back.data()[0] == 10);
  CHECK(back.data()[2] == 30);

  oa::AudioBuffer buf(100, oa::AudioFormat{16000, 2});
  for (int i = 0; i < 100; ++i) {
    buf.data()[i * 2] = 0.1f;
    buf.data()[i * 2 + 1] = -0.2f;
  }
  cv::Mat am = oa::opencv_bridge::audio_to_mat(buf, true);
  CHECK(am.rows == 100);
  CHECK(am.cols == 2);
  CHECK(std::fabs(am.at<float>(0, 1) + 0.2f) < 1e-6f);

  oa::AudioBuffer round = oa::opencv_bridge::mat_to_audio(am, 16000);
  CHECK(round.num_frames() == 100);
  CHECK(round.num_channels() == 2);
  CHECK(std::fabs(round.data()[1] + 0.2f) < 1e-6f);

  oa::Spectrogram spec;
  spec.n_frames = 4;
  spec.n_bins = 8;
  spec.data.assign(32, 1.5f);
  cv::Mat sm = oa::opencv_bridge::spectrogram_to_mat(spec, true);
  CHECK(sm.rows == 4);
  CHECK(sm.cols == 8);
  CHECK(std::fabs(sm.at<float>(2, 3) - 1.5f) < 1e-6f);

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_opencv_bridge OK\n";
  return 0;
}
