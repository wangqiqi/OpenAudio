#include <oa/core/core.hpp>

#include <cmath>
#include <iostream>
#include <vector>

static int g_failures = 0;

#define CHECK(cond)                                                                          \
  do {                                                                                       \
    if (!(cond)) {                                                                           \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #cond << std::endl;      \
      ++g_failures;                                                                          \
    }                                                                                        \
  } while (0)

int main() {
  CHECK(oa::version() != nullptr);
  CHECK(oa::version()[0] != '\0');
  CHECK(oa::version_major() >= 0);
  CHECK(oa::version_minor() >= 0);
  CHECK(oa::version_patch() >= 0);

  oa::AudioBuffer buf(100, oa::AudioFormat{16000, 1});
  CHECK(buf.num_frames() == 100);
  CHECK(buf.num_channels() == 1);
  CHECK(buf.num_samples() == 100);
  buf.data()[0] = 0.5f;
  buf.apply_gain(2.f);
  CHECK(std::fabs(buf.data()[0] - 1.f) < 1e-6f);

  auto slice = buf.view(10, 20);
  CHECK(slice.num_frames() == 20);
  // view() is a deep-copied slice — mutations must not affect the parent.
  const float parent_at_10 = buf.data()[10];
  slice.data()[0] = -9.f;
  CHECK(std::fabs(buf.data()[10] - parent_at_10) < 1e-6f);

  auto cloned = buf.clone();
  CHECK(cloned.num_frames() == buf.num_frames());
  cloned.data()[0] = -1.f;
  CHECK(std::fabs(buf.data()[0] - 1.f) < 1e-6f);

  oa::Status ok = oa::Status::OK();
  CHECK(ok);
  oa::Status err = oa::Status::error(oa::StatusCode::InvalidArg, "bad");
  CHECK(!err);
  CHECK(err.message() == "bad");

  oa::StatusOr<int> sor(42);
  CHECK(sor.ok());
  CHECK(*sor == 42);
  oa::StatusOr<int> bad(oa::Status::error(oa::StatusCode::IoError, "io"));
  CHECK(!bad.ok());

  oa::Image img(32, 16, 3);
  CHECK(img.width() == 32);
  CHECK(img.height() == 16);
  img.fill(255, 0, 0);
  CHECK(img.data()[0] == 255);

  oa::Spectrogram spec;
  spec.n_frames = 2;
  spec.n_bins = 4;
  spec.data.assign(8, 0.f);
  spec.at(1, 2) = 3.5f;
  CHECK(std::fabs(spec.at(1, 2) - 3.5f) < 1e-6f);

  // parallel_for: identical coverage serial vs parallel.
  CHECK(oa::getNumThreads() == 1);  // deterministic default
  std::vector<long long> cells(1000, 0);
  auto fill = [&cells](int b, int e) {
    for (int i = b; i < e; ++i) {
      cells[i] = i * 3 + 1;
    }
  };
  oa::parallel_for(0, 1000, 7, fill);
  const std::vector<long long> serial = cells;
  std::fill(cells.begin(), cells.end(), 0LL);
  oa::setNumThreads(4);
  oa::parallel_for(0, 1000, 7, fill);
  CHECK(cells == serial);
  oa::setNumThreads(-3);  // clamped to 1
  CHECK(oa::getNumThreads() == 1);

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_core OK\n";
  return 0;
}
