#include <oa/opencv_bridge/opencv_bridge.hpp>
#include <oa/opencv_bridge/sync.hpp>

#include <cmath>
#include <cstdint>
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

  // A/V sync: frame <-> sample mapping and the audio span for a frame range.
  {
    oa::opencv_bridge::AvSync sync;
    sync.sample_rate = 48000;
    sync.fps = 30.0;
    CHECK(oa::opencv_bridge::frame_to_sample(0, sync) == 0);
    CHECK(oa::opencv_bridge::frame_to_sample(30, sync) == 48000);
    CHECK(oa::opencv_bridge::sample_to_frame(48000, sync) == 30);
    CHECK(oa::opencv_bridge::sample_to_frame(47999, sync) == 29);
    CHECK(oa::opencv_bridge::frame_to_microseconds(30, 30.0) == 1000000);

    oa::opencv_bridge::AvSync ntsc;
    ntsc.sample_rate = 48000;
    ntsc.fps = 30000.0 / 1001.0;  // 29.97
    const std::int64_t ntsc_sample = oa::opencv_bridge::frame_to_sample(300, ntsc);
    CHECK(std::llabs(oa::opencv_bridge::sample_to_frame(ntsc_sample, ntsc) - 300) <= 1);

    oa::AudioBuffer audio(48000, oa::AudioFormat{48000, 2});
    for (int i = 0; i < audio.num_frames(); ++i) {
      audio.data()[static_cast<std::size_t>(i) * 2] = static_cast<float>(i);
      audio.data()[static_cast<std::size_t>(i) * 2 + 1] = -static_cast<float>(i);
    }
    auto slice = oa::opencv_bridge::audio_slice_for_frames(audio, 10, 10, 30.0);
    CHECK(slice.num_frames() == 16000);
    CHECK(slice.sample_rate() == 48000 && slice.num_channels() == 2);
    CHECK(slice.data()[0] == 16000.f);
    CHECK(slice.data()[1] == -16000.f);
    CHECK(slice.data()[static_cast<std::size_t>(15999) * 2] == 31999.f);

    auto past = oa::opencv_bridge::audio_slice_for_frames(audio, 2000, 10, 30.0);
    CHECK(past.num_frames() == 0);
    auto before = oa::opencv_bridge::audio_slice_for_frames(audio, -5, 2, 30.0);
    CHECK(before.num_frames() == 0);
    CHECK(audio.num_frames() == 48000);  // slicing does not touch the source
  }

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_opencv_bridge OK\n";
  return 0;
}
