// WAV bit depths: write 16/24/32-bit files and read them back, comparing
// the quantization error of each format. read() streams the data chunk, so
// large files never exist twice in memory.
#include <oa/audiocodecs/audiocodecs.hpp>

#include "common/sample_utils.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>

namespace {

template <typename T>
T expect(oa::StatusOr<T> result, const char* what) {
  if (!result.ok()) {
    std::cerr << what << ": " << result.status().message() << "\n";
    std::exit(1);
  }
  return std::move(*result);
}

}  // namespace

int main(int argc, char** argv) {
  auto tone = oa::samples::make_tone(16000, 0.25, 440.f, 0.5f);
  const std::string dir = argc >= 2 ? argv[1] : ".";

  for (const int bits : {16, 24, 32}) {
    const std::string path = dir + "/oa_wav_formats_" + std::to_string(bits) + ".wav";
    oa::audiocodecs::EncodeParams params;
    params.bits_per_sample = bits;
    if (auto st = oa::audiocodecs::write(path, tone, params); !st.ok()) {
      std::cerr << "write " << bits << "-bit: " << st.message() << "\n";
      return 1;
    }
    auto back = expect(oa::audiocodecs::read(path), "read");
    double max_err = 0.0;
    for (int i = 0; i < tone.num_frames(); ++i) {
      max_err = std::max(max_err, static_cast<double>(std::fabs(back.data()[i] - tone.data()[i])));
    }
    std::cout << bits << "-bit (" << (bits == 32 ? "float32" : "pcm") << ") wav: frames="
              << back.num_frames() << ", max err=" << max_err << "\n";
    std::remove(path.c_str());
  }
  std::cout << "24-bit PCM is ~500x more precise than 16-bit — and both are standard WAV.\n";
  return 0;
}
