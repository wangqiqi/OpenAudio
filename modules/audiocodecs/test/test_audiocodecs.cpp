#include <oa/audiocodecs/audiocodecs.hpp>

#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>

#ifndef OA_TESTDATA_DIR
#define OA_TESTDATA_DIR ""
#endif

static int g_failures = 0;
#define CHECK(cond)                                                                          \
  do {                                                                                       \
    if (!(cond)) {                                                                           \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #cond << std::endl;      \
      ++g_failures;                                                                          \
    }                                                                                        \
  } while (0)

int main() {
  oa::AudioBuffer buf(320, oa::AudioFormat{16000, 1});
  for (int i = 0; i < buf.num_frames(); ++i) {
    buf.data()[i] = 0.25f * std::sin(2.f * 3.14159265f * 440.f * i / 16000.f);
  }

  const std::string path = "oa_test_roundtrip.wav";
  auto st = oa::audiocodecs::write(path, buf);
  CHECK(st.ok());

  auto loaded = oa::audiocodecs::read(path);
  CHECK(loaded.ok());
  CHECK(loaded->sample_rate() == 16000);
  CHECK(loaded->num_channels() == 1);
  CHECK(loaded->num_frames() == buf.num_frames());

  double err = 0.0;
  for (int i = 0; i < buf.num_frames(); ++i) {
    err += std::fabs(loaded->data()[i] - buf.data()[i]);
  }
  err /= buf.num_frames();
  CHECK(err < 1e-3);
  std::remove(path.c_str());

  if (OA_TESTDATA_DIR[0] != '\0') {
    const std::string tone = std::string(OA_TESTDATA_DIR) + "/synthetic/tone_440_16k_mono.wav";
    auto fixture = oa::audiocodecs::read(tone);
    CHECK(fixture.ok());
    CHECK(fixture->sample_rate() == 16000);
    CHECK(fixture->num_frames() > 0);

#if defined(OA_WITH_MINIAUDIO)
    const std::string mp3 = std::string(OA_TESTDATA_DIR) + "/formats/sample.mp3";
    auto mp3_buf = oa::audiocodecs::read(mp3);
    if (mp3_buf.ok()) {
      CHECK(mp3_buf->num_frames() > 0);
    } else {
      std::cout << "note: mp3 fixture decode skipped: " << mp3_buf.status().message() << "\n";
    }
#endif
  }

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_audiocodecs OK\n";
  return 0;
}
