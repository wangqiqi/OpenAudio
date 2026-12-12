#include <oa/dnn/dnn.hpp>

#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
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
  // The null backend is always present: it is the "no runtime linked" answer.
  auto null_session = oa::dnn::createSession("null");
  CHECK(null_session.ok());
  if (null_session.ok()) {
    CHECK(null_session->backend_name() == "null");
    CHECK(!null_session->load("does-not-exist.onnx").ok());
  }
  auto unknown = oa::dnn::createSession("nope");
  CHECK(unknown.ok());  // unknown names degrade to null, not a crash

#if defined(OA_WITH_ONNXRUNTIME)
  auto session = oa::dnn::createSession("onnxruntime");
  CHECK(session.ok());
  if (session.ok()) {
    CHECK(session->backend_name() == "onnxruntime");
    const std::string model = std::string(OA_TESTDATA_DIR) + "/models/identity.onnx";
    CHECK(session->load(model).ok());

    oa::dnn::Tensor input;
    input.shape = {1, 3};
    input.data = {1.5f, -2.0f, 3.25f};
    auto output = session->run({input});
    CHECK(output.ok());
    if (output.ok()) {
      CHECK(output->size() == 1);
      if (output->size() == 1) {
        CHECK((*output)[0].shape == std::vector<std::int64_t>({1, 3}));
        CHECK((*output)[0].data.size() == input.data.size());
        for (std::size_t i = 0; i < input.data.size() && i < (*output)[0].data.size(); ++i) {
          CHECK(std::fabs((*output)[0].data[i] - input.data[i]) < 1e-6f);
        }
      }
    }

    // A missing model is an error, not a crash, and the session forgets its
    // previous model on unload.
    CHECK(!session->load(model + ".missing").ok());
    session->unload();
    CHECK(!session->run({input}).ok());
  }
#else
  std::cout << "test_dnn: onnxruntime backend not built (WITH_ONNXRUNTIME=OFF)\n";
#endif

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_dnn OK\n";
  return 0;
}
