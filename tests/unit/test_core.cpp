#include <oa/core/core.hpp>

#include <atomic>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

static int g_failures = 0;

// Log-hook capture (see the S-3 block in main).
static int g_log_calls = 0;
static std::string g_log_msg;
static void capture_sink(void*, oa::LogLevel, const char* msg) {
  ++g_log_calls;
  g_log_msg = msg;
}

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

  // Shared-storage ROI (Mat-style): view_shared and plain copies alias.
  {
    auto roi = buf.view_shared(10, 20);
    CHECK(roi.num_frames() == 20);
    roi.data()[0] = 7.f;
    CHECK(std::fabs(buf.data()[10] - 7.f) < 1e-6f);
    buf.data()[11] = -3.f;
    CHECK(std::fabs(roi.data()[1] - (-3.f)) < 1e-6f);

    auto copied = roi;  // plain copy shares storage too
    copied.data()[1] = 9.f;
    CHECK(std::fabs(buf.data()[11] - 9.f) < 1e-6f);

    auto deep = roi.clone();
    deep.data()[1] = 0.f;
    CHECK(std::fabs(buf.data()[11] - 9.f) < 1e-6f);  // clone is independent

    auto deep_view = buf.view(10, 20);  // view() stays a deep copy
    deep_view.data()[2] = 5.f;
    CHECK(std::fabs(buf.data()[12]) < 1e-6f);  // parent unaffected
  }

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

  // Completion accounting under a snatching worker: with a single chunk a
  // pool worker can take it off the queue the instant it is enqueued.
  // (Regression: the pending count was incremented after enqueue, so such a
  // snatch decremented one short of the expected and the caller, seeing a
  // nonzero count with an empty queue, never woke up.) Hangs here mean the
  // race came back.
  oa::setNumThreads(4);
  {
    std::atomic<int> ran{0};
    for (int i = 0; i < 20000; ++i) {
      oa::parallel_for(0, 8, 8, [&ran](int b, int e) { ran.fetch_add(e - b); });
    }
    for (int i = 0; i < 2000; ++i) {
      oa::parallel_for(0, 64, 7, [&ran](int b, int e) { ran.fetch_add(e - b); });
    }
    CHECK(ran.load() == 20000 * 8 + 2000 * 64);
  }
  oa::setNumThreads(1);  // back to the deterministic default
  CHECK(oa::getNumThreads() == 1);

  // Buffer ops: arithmetic, composition, channel transforms.
  {
    oa::AudioBuffer a(100, oa::AudioFormat{16000, 2});
    oa::AudioBuffer b(100, oa::AudioFormat{16000, 2});
    for (int i = 0; i < 100; ++i) {
      a.data()[i * 2] = 0.5f;
      a.data()[i * 2 + 1] = -0.25f;
      b.data()[i * 2] = 0.25f;
      b.data()[i * 2 + 1] = 0.25f;
    }
    auto s = oa::add(a, b);
    CHECK(s.ok());
    CHECK(std::fabs(s->data()[0] - 0.75f) < 1e-6f);
    auto mw = oa::mix_weighted(a, 0.6f, b, 0.4f);
    CHECK(mw.ok());
    CHECK(std::fabs(mw->data()[0] - 0.4f) < 1e-6f);
    oa::AudioBuffer shortb(50, oa::AudioFormat{16000, 2});
    CHECK(!oa::add(a, shortb).ok());  // layout mismatch

    auto cc = oa::concat(a, b);
    CHECK(cc.ok());
    CHECK(cc->num_frames() == 200);
    CHECK(std::fabs(cc->data()[200] - 0.25f) < 1e-6f);

    auto rev = oa::reverse(a);
    CHECK(std::fabs(rev.data()[0] - a.data()[98 * 2]) < 1e-6f);

    auto pd = oa::pad(a, 5, 7);
    CHECK(pd.ok());
    CHECK(pd->num_frames() == 112);
    CHECK(std::fabs(pd->data()[5 * 2] - 0.5f) < 1e-6f);

    auto cl = oa::clip(*s, -0.5f, 0.5f);
    CHECK(std::fabs(cl.data()[0] - 0.5f) < 1e-6f);

    auto np = oa::normalize_peak(a, 1.f);
    CHECK(np.ok());
    CHECK(std::fabs(np->data()[0] - 1.f) < 1e-6f);
    oa::AudioBuffer silence(10, oa::AudioFormat{16000, 1});
    CHECK(!oa::normalize_rms(silence, 0.1f).ok());
    auto nr = oa::normalize_rms(a, 0.2f);
    CHECK(nr.ok());

    auto q8 = oa::quantize(a, 8);
    CHECK(q8.ok());
    CHECK(std::fabs(q8->data()[1] - (-32.0 / 127.0)) < 1e-6f);
    CHECK(!oa::quantize(a, 12).ok());

    auto sp = oa::split_channels(a);
    CHECK(sp.ok());
    CHECK(sp->size() == 2);
    CHECK(std::fabs((*sp)[0].data()[0] - 0.5f) < 1e-6f);
    auto mg = oa::merge_channels(*sp);
    CHECK(mg.ok());
    CHECK(mg->num_channels() == 2);
    CHECK(mg->data()[0] == a.data()[0] && mg->data()[1] == a.data()[1]);

    auto cv1 = oa::convert_channels(a, 1);
    CHECK(cv1.ok());
    CHECK(std::fabs(cv1->data()[0] - 0.125f) < 1e-6f);
    auto cv4 = oa::convert_channels(*cv1, 4);
    CHECK(cv4.ok());
    CHECK(cv4->num_channels() == 4);
    CHECK(!oa::convert_channels(a, 3).ok());  // 2 -> 3 is undefined

    auto sw = oa::swap_stereo(a);
    CHECK(sw.ok());
    CHECK(std::fabs(sw->data()[0] - (-0.25f)) < 1e-6f);
    CHECK(!oa::swap_stereo(*cv1).ok());  // mono rejected
  }

  // Log hook (S-3): the default state is silent; a registered sink
  // receives exactly the emitted line and removal restores silence.
  {
    oa::log_line(oa::LogLevel::Warning, "core: no sink yet");
    CHECK(g_log_calls == 0);

    oa::set_log_sink(capture_sink);
    oa::log_line(oa::LogLevel::Warning, "core: sink test");
    CHECK(g_log_calls == 1);
    CHECK(g_log_msg == "core: sink test");

    oa::set_log_sink(nullptr);
    oa::log_line(oa::LogLevel::Error, "core: after removal");
    CHECK(g_log_calls == 1);
  }

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_core OK\n";
  return 0;
}
