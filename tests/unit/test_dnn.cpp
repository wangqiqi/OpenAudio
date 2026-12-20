#include <oa/dnn/bundle.hpp>
#include <oa/dnn/dnn.hpp>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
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

// Log-hook capture (see the unknown-backend block in main).
static int g_log_calls = 0;
static std::string g_log_msg;
static void capture_sink(void*, oa::LogLevel, const char* msg) {
  ++g_log_calls;
  g_log_msg = msg;
}

// Bundle fixture helper: write a MANIFEST into a fresh temp bundle dir.
static std::string make_bundle(const std::string& name, const std::string& manifest) {
  const std::string dir = "oa_test_bundles/" + name;
  std::filesystem::create_directories(dir);
  std::ofstream ofs(dir + "/MANIFEST");
  ofs << manifest;
  return dir;
}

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

  // ... and the degradation is observable (S-3): the warning names the
  // backend through the log hook, then removal restores silence.
  oa::set_log_sink(capture_sink);
  auto unknown_logged = oa::dnn::createSession("made-up-backend");
  oa::set_log_sink(nullptr);
  CHECK(unknown_logged.ok());
  CHECK(g_log_calls == 1);
  CHECK(g_log_msg.find("made-up-backend") != std::string::npos);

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

  // Bool tensor storage (TASK-273: silero use_cache_branch / moonshine flag
  // inputs ride on DataType::Bool; the compat layer stores 0/1 bytes).
  {
    oa::dnn::Tensor b;
    b.type = oa::dnn::DataType::Bool;
    b.shape = {1, 2};
    b.b_data = {1, 0};
    CHECK(b.numel() == 2);
    oa::dnn::Tensor copy = b;
    CHECK(copy.type == oa::dnn::DataType::Bool);
    CHECK(copy.b_data.size() == 2 && copy.b_data[0] == 1 && copy.b_data[1] == 0);
  }

  // --- bundle MANIFEST + license admission (TASK-270, D2 policy) ---
  {
    const auto good = make_bundle("good",
                                  "# OpenAudio bundle\nschema_version = 1\n"
                                  "name = whisper-tiny\nlicense = MIT\n"
                                  "source_url = https://example.com/x\n"
                                  "quantization = q5_0\n");
    auto good_m = oa::dnn::loadBundleManifest(good);
    CHECK(good_m.ok());
    if (good_m.ok()) {
      CHECK(good_m->name == "whisper-tiny");
      CHECK(good_m->license == "MIT");
      CHECK(good_m->get("quantization") == "q5_0");  // extra key preserved
      CHECK(oa::dnn::validateBundle(*good_m).ok());
    }

    // Missing required key -> load error.
    const auto missing = make_bundle("missing", "schema_version = 1\nname = x\n");
    CHECK(!oa::dnn::loadBundleManifest(missing).ok());

    // Default-reject: GPL / NC / custom community licenses never admitted.
    const auto gpl = make_bundle("gpl",
                                 "schema_version = 1\nname = y\nlicense = GPL-3.0-only\n");
    auto gpl_m = oa::dnn::loadBundleManifest(gpl);
    CHECK(gpl_m.ok());
    if (gpl_m.ok()) {
      CHECK(!oa::dnn::validateBundle(*gpl_m).ok());
      CHECK(!oa::dnn::validateBundle(
          *gpl_m, oa::dnn::BundleLicensePolicy(std::vector<std::string>{"Apache-2.0"})).ok());
    }
    const auto custom = make_bundle("custom",
                                    "schema_version = 1\nname = z\n"
                                    "license = Fish Audio Community License v1.0\n");
    auto custom_m = oa::dnn::loadBundleManifest(custom);
    CHECK(custom_m.ok());
    if (custom_m.ok()) {
      CHECK(!oa::dnn::validateBundle(*custom_m).ok());
    }

    // Case-insensitive allowlist match; custom policy can narrow it.
    const auto apache_upper = make_bundle("apache_upper",
                                          "schema_version = 1\nname = w\n"
                                          "license = APACHE-2.0\n");
    auto ap = oa::dnn::loadBundleManifest(apache_upper);
    CHECK(ap.ok());
    if (ap.ok()) {
      CHECK(oa::dnn::validateBundle(*ap).ok());
      CHECK(!oa::dnn::validateBundle(*ap, oa::dnn::BundleLicensePolicy(std::vector<std::string>{"MIT"})).ok());
    }

    // CC-BY-4.0: admitted but source_url + attribution are mandatory.
    const auto cc_bad = make_bundle("ccby_bad",
                                    "schema_version = 1\nname = a\nlicense = CC-BY-4.0\n");
    auto cc_bad_m = oa::dnn::loadBundleManifest(cc_bad);
    CHECK(cc_bad_m.ok());
    if (cc_bad_m.ok()) {
      CHECK(!oa::dnn::validateBundle(*cc_bad_m).ok());
    }
    const auto cc_ok = make_bundle("ccby_good",
                                   "schema_version = 1\nname = b\nlicense = CC-BY-4.0\n"
                                   "source_url = https://example.org/weights\n"
                                   "attribution = Someone\n");
    auto cc_ok_m = oa::dnn::loadBundleManifest(cc_ok);
    CHECK(cc_ok_m.ok());
    if (cc_ok_m.ok()) {
      CHECK(oa::dnn::validateBundle(*cc_ok_m).ok());
    }

    // Unknown schema version -> validate error; missing MANIFEST -> load error;
    // malformed line (no '=') -> load error.
    const auto bad_schema = make_bundle("bad_schema",
                                        "schema_version = 9\nname = c\nlicense = MIT\n");
    auto bs = oa::dnn::loadBundleManifest(bad_schema);
    CHECK(bs.ok());
    if (bs.ok()) {
      CHECK(!oa::dnn::validateBundle(*bs).ok());
    }
    CHECK(!oa::dnn::loadBundleManifest("oa_test_bundles/nope").ok());
    const auto malformed = make_bundle("malformed", "just some text\n");
    CHECK(!oa::dnn::loadBundleManifest(malformed).ok());

    std::filesystem::remove_all("oa_test_bundles");
  }

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_dnn OK\n";
  return 0;
}
