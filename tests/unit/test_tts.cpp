// oa::tts tests (TASK-276/278): the text entry point runs the full chain
// (bundle lexicon + in-tree G2P-lite → phoneme ids → audio), with OOV text an
// explicit error; the phoneme-id pipeline is exercised end to end against a
// registered fake voice backend — output shape, sample rate, error paths — with
// no real model anywhere. The real piper voice (zh_CN-chaowen-medium) rides the
// OPENAUDIO_TTS_MODEL_DIR env (verify_real_models.py --suite tts).
#include <oa/tts/tts.hpp>
#include <oa/dnn/dnn.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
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

namespace {

// Captured inputs land in process-level slots: the one-shot pipeline owns
// (and destroys) each backend instance, so pointers into it would dangle.
static std::vector<float> g_last_scales;
static std::vector<std::int64_t> g_last_ids;

// Fake VITS backend: records the last scales tensor (so length_scale
// override can be asserted) and answers with a fixed 0.1 s waveform.
class FakeTtsBackend : public oa::dnn::InferenceBackend {
 public:
  std::string name() const override { return "oa_fake_tts"; }

  oa::Status load(const std::string& /*path*/, const oa::dnn::SessionOptions& /*opt*/) override {
    return oa::Status::OK();
  }

  oa::StatusOr<std::vector<oa::dnn::Tensor>> run(
      const std::vector<oa::dnn::Tensor>& inputs,
      const std::vector<std::string>& /*input_names*/,
      const std::vector<std::string>& /*output_names*/) override {
    // input [1,N] int64, input_lengths [1] int64, scales [3] float
    if (inputs.size() < 3 || inputs[2].data.size() != 3) {
      return oa::Status::error(oa::StatusCode::BackendError, "fake tts: bad inputs");
    }
    g_last_scales = inputs[2].data;
    g_last_ids = inputs[0].i64_data;

    oa::dnn::Tensor audio;
    audio.type = oa::dnn::DataType::Float32;
    audio.shape = {1, 1, 1, 2205};
    audio.data.resize(2205);
    for (std::size_t i = 0; i < audio.data.size(); ++i) {
      audio.data[i] = 0.25f;  // non-zero, in range
    }
    return std::vector<oa::dnn::Tensor>{audio};
  }

  void unload() override {}
};

std::unique_ptr<oa::dnn::InferenceBackend> make_fake_tts_backend() {
  return std::unique_ptr<oa::dnn::InferenceBackend>(std::make_unique<FakeTtsBackend>());
}

// Temp voice bundle: MANIFEST (piper-vits-1) + empty onnx + minimal config.
std::string make_fake_voice_bundle(const std::string& name = "oa_test_tts_bundle",
                                   const std::string& architecture = "piper-vits-1",
                                   bool with_lexicon = true) {
  const std::string dir = name;
  std::filesystem::create_directories(dir);
  {
    std::ofstream ofs(dir + "/MANIFEST");
    ofs << "schema_version = 1\nname = fake-voice\nlicense = MIT\n"
           "architecture = " << architecture << "\n"
           "model = voice.onnx\nvoice_config = voice.json\n";
    if (with_lexicon) {
      ofs << "lexicon = lexicon.txt\n";
    }
  }
  {
    std::ofstream ofs(dir + "/voice.onnx");
    ofs << "x";
  }
  {
    std::ofstream ofs(dir + "/voice.json");
    ofs << "{\"audio\": {\"sample_rate\": 22050}, "
           "\"inference\": {\"noise_scale\": 0.5, \"length_scale\": 1.0, \"noise_w\": 0.333}, "
           "\"num_symbols\": 7, "
           "\"phoneme_id_map\": {\"_\": [0], \"^\": [1], \"$\": [2], \"a\": [3], \"o\": [4], \"3\": [5], \"。\": [6]}}";
  }
  if (with_lexicon) {
    // Minimal D1 lexicon: the phrase entry overrides the character default
    // (multi-pronunciation fixture: "银行" reads differently than "行").
    std::ofstream ofs(dir + "/lexicon.txt");
    ofs << "\u4f60\u597d\ta o 3\n"     // 你好 → a o 3
        << "\u94f6\u884c\ta 3\n"       // 银行 → a 3 (phrase wins)
        << "\u94f6\to\n"                // 银 → o (character default)
        << "\u884c\to 3\n"              // 行 → o 3 (character default)
        << "\u3002\t\u3002\n";         // 。 → 。
  }
  return dir;
}

}  // namespace

int main() {
  // ── Text entry without a bundle: plain validation error ───────────────────
  // (Since TASK-278 synthesize(text) runs the full chain; a bundle without a
  // lexicon segment keeps the explicit-error contract — see the no-lexicon
  // case in the fake pipeline below, and the real-voice OOV case at the end.)
  {
    auto r = oa::tts::synthesize("hello world", {});
    CHECK(!r.ok());
    CHECK(r.status().message().find("model_path") != std::string::npos);
  }

  // ── Fake-backend pipeline (runs in every build, no real model) ────────────
  {
    CHECK(oa::dnn::registerBackend("oa_fake_tts", make_fake_tts_backend).ok());
    const std::string bundle = make_fake_voice_bundle();

    oa::tts::VoiceOptions opts;
    opts.model_path = bundle;
    opts.backend = "oa_fake_tts";

    // Missing ids → error.
    CHECK(!oa::tts::synthesizePhonemeIds({}, opts).ok());

    // Out-of-range id → error naming the bound.
    auto oob = oa::tts::synthesizePhonemeIds({3, 99}, opts);
    CHECK(!oob.ok());
    CHECK(oob.status().message().find("out of range") != std::string::npos);

    // Happy path: ids wrapped in BOS/EOS (1 ... 2), audio at voice rate.
    auto audio = oa::tts::synthesizePhonemeIds({3, 4, 5}, opts);
    CHECK(audio.ok());
    if (audio.ok()) {
      CHECK(audio.value().sample_rate() == 22050);
      CHECK(audio.value().num_channels() == 1);
      CHECK(audio.value().num_samples() == 2205);
      for (std::size_t i = 0; i < audio.value().num_samples(); ++i) {
        const float v = audio.value().data()[i];
        CHECK(v >= -1.0f && v <= 1.0f);
      }
      CHECK(g_last_ids.size() == 5);
      CHECK(g_last_ids.front() == 1);  // BOS ^
      CHECK(g_last_ids.back() == 2);   // EOS $
      CHECK(g_last_scales[0] == 0.5f);   // noise_scale from config
      CHECK(g_last_scales[1] == 1.0f);   // config length_scale
      CHECK(std::fabs(g_last_scales[2] - 0.333f) < 1e-3f);
    }

    // length_scale override reaches the model.
    opts.length_scale = 1.75f;
    auto slower = oa::tts::synthesizePhonemeIds({3}, opts);
    CHECK(slower.ok());
    CHECK(std::fabs(g_last_scales[1] - 1.75f) < 1e-6f);
    opts.length_scale = 0.0f;

    // ── G2P text entry (TASK-278): lexicon + longest-match + BOS/EOS ──────
    {
      auto hello = oa::tts::synthesize("\u4f60\u597d", opts);  // 你好
      CHECK(hello.ok());
      CHECK(g_last_ids.size() == 5);                       // BOS + 3 + EOS
      CHECK(g_last_ids.front() == 1 && g_last_ids.back() == 2);

      // Multi-pronunciation: the phrase entry wins over the per-character
      // defaults ("银行" → a o 4, NOT 银→3 + 行→o 3 = 3 4 5).
      auto bank = oa::tts::synthesize("\u94f6\u884c", opts);
      CHECK(bank.ok());
      CHECK((g_last_ids == std::vector<std::int64_t>({1, 3, 5, 2})));  // a=3, 3=5
      // The character default still applies to the bare character.
      auto xing = oa::tts::synthesize("\u884c", opts);
      CHECK(xing.ok());
      CHECK((g_last_ids == std::vector<std::int64_t>({1, 4, 5, 2})));

      // Whitespace is skipped before matching.
      auto spaced = oa::tts::synthesize("  \u4f60\u597d  ", opts);
      CHECK(spaced.ok());

      CHECK((g_last_ids == std::vector<std::int64_t>({1, 3, 4, 5, 2})));

      // Latin/digits are an explicit error listing the OOV pieces — never
      // a silent guess.
      auto oov = oa::tts::synthesize("Hello \u4f60\u597d 123", opts);
      CHECK(!oov.ok());
      CHECK(oov.status().message().find("no lexicon entry") != std::string::npos);
      CHECK(oov.status().message().find("'H'") != std::string::npos);
    }

    // A bundle without a lexicon segment keeps the text entry an error.
    {
      const std::string no_lex = make_fake_voice_bundle("oa_test_tts_no_lex", "piper-vits-1", false);
      oa::tts::VoiceOptions bad = opts;
      bad.model_path = no_lex;
      auto rejected = oa::tts::synthesize("\u4f60\u597d", bad);
      CHECK(!rejected.ok());
      CHECK(rejected.status().message().find("lexicon") != std::string::npos);
      std::filesystem::remove_all(no_lex);
    }

    // ── Error paths: bad MANIFEST / architecture / missing files ────────────
    {
      const std::string bad_lic = make_fake_voice_bundle("oa_test_tts_bad_lic");
      {
        std::ofstream ofs(bad_lic + "/MANIFEST");
        ofs << "schema_version = 1\nname = sneaky\nlicense = GPL-3.0-only\n"
               "architecture = piper-vits-1\nmodel = voice.onnx\nvoice_config = voice.json\n";
      }
      oa::tts::VoiceOptions bad;
      bad.model_path = bad_lic;
      auto rejected = oa::tts::synthesizePhonemeIds({3}, bad);
      CHECK(!rejected.ok());
      CHECK(rejected.status().message().find("allowlist") != std::string::npos);
      std::filesystem::remove_all(bad_lic);
    }
    {
      const std::string wrong_arch = make_fake_voice_bundle("oa_test_tts_wrong_arch", "vits-random");
      oa::tts::VoiceOptions bad;
      bad.model_path = wrong_arch;
      bad.backend = "oa_fake_tts";
      auto rejected = oa::tts::synthesizePhonemeIds({3}, bad);
      CHECK(!rejected.ok());
      CHECK(rejected.status().message().find("piper-vits-1") != std::string::npos);
      std::filesystem::remove_all(wrong_arch);
    }
    {
      // Config missing → error (model would load, config is required).
      const std::string no_cfg = make_fake_voice_bundle("oa_test_tts_no_cfg");
      std::filesystem::remove(no_cfg + "/voice.json");
      oa::tts::VoiceOptions bad;
      bad.model_path = no_cfg;
      bad.backend = "oa_fake_tts";
      auto rejected = oa::tts::synthesizePhonemeIds({3}, bad);
      CHECK(!rejected.ok());
      CHECK(rejected.status().message().find("voice config") != std::string::npos);
      std::filesystem::remove_all(no_cfg);
    }
    {
      // FB-6: a deeply nested voice_config must be rejected with an error Status,
      // not crash the process (parseValue <-> parseArray mutual recursion is
      // bounded at kMaxDepth, mirroring the annotation JSON parser).
      const std::string deep = make_fake_voice_bundle("oa_test_tts_deep");
      {
        std::ofstream ofs(deep + "/voice.json");
        ofs << std::string(1000, '[') << std::string(1000, ']');
      }
      oa::tts::VoiceOptions bad;
      bad.model_path = deep;
      bad.backend = "oa_fake_tts";
      auto rejected = oa::tts::synthesizePhonemeIds({3}, bad);
      CHECK(!rejected.ok());
      CHECK(rejected.status().message().find("depth") != std::string::npos);
      std::filesystem::remove_all(deep);
    }
    {
      // S-13: a malformed number in voice_config is rejected, not silently
      // truncated to a prefix value (strtod endptr must consume the whole token).
      const std::string bad_num = make_fake_voice_bundle("oa_test_tts_bad_num");
      {
        std::ofstream ofs(bad_num + "/voice.json");
        ofs << "{\"audio\": {\"sample_rate\": 1.2.3}}";  // two dots: malformed
      }
      oa::tts::VoiceOptions bad;
      bad.model_path = bad_num;
      bad.backend = "oa_fake_tts";
      auto rejected = oa::tts::synthesizePhonemeIds({3}, bad);
      CHECK(!rejected.ok());
      CHECK(rejected.status().message().find("number") != std::string::npos);
      std::filesystem::remove_all(bad_num);
    }
    {
      // S-13: a \u escape with a non-hex digit is rejected, not decoded from a prefix.
      const std::string bad_esc = make_fake_voice_bundle("oa_test_tts_bad_esc");
      {
        std::ofstream ofs(bad_esc + "/voice.json");
        ofs << "{\"phoneme_id_map\": {\"\\uXY1Z\": [0]}}";  // X/Y/Z are not hex
      }
      oa::tts::VoiceOptions bad;
      bad.model_path = bad_esc;
      bad.backend = "oa_fake_tts";
      auto rejected = oa::tts::synthesizePhonemeIds({3}, bad);
      CHECK(!rejected.ok());
      CHECK(rejected.status().message().find("hex") != std::string::npos);
      std::filesystem::remove_all(bad_esc);
    }

    std::filesystem::remove_all(bundle);
    std::cout << "test_tts: fake pipeline OK" << std::endl;
  }

  // ── Real voice (zh_CN-chaowen-medium): "ni3 hao3" through the real VITS ──
  {
    const char* env = std::getenv("OPENAUDIO_TTS_MODEL_DIR");
    if (env && std::strlen(env) > 0) {
      const std::string bundle(env);
      oa::tts::VoiceOptions opts;
      opts.model_path = bundle;

      // phoneme_id_map for the real voice: ni3 hao3 (你好) in pinyin.
      // Config keys: n, i, 3, h, ao (+ BOS ^ / EOS $).
      auto voice_cfg_text = [&bundle]() {
        std::ifstream ifs(bundle + "/voice.json", std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(ifs)),
                           std::istreambuf_iterator<char>());
      }();
      CHECK(!voice_cfg_text.empty());

      // The real map (pinyin symbols incl. tone digits) — ids from the
      // shipped config: ^=1, $=2, n=14, i=33, 3=?(tone), h=11, ao=28.
      // Rather than hardcoding, assert via a synthesis round trip with
      // ids picked from a small known set: use "n i 3 h ao 3" symbolic ids
      // resolved from the JSON by a tiny inline scan.
      auto map_id = [&voice_cfg_text](const std::string& sym) -> int {
        const std::string key = "\"" + sym + "\": [";
        std::size_t p = voice_cfg_text.find(key);
        if (p == std::string::npos) {
          return -1;
        }
        return std::atoi(voice_cfg_text.c_str() + p + key.size());
      };
      const int bos = map_id("^");
      const int eos = map_id("$");
      std::vector<std::int64_t> ids;
      bool ids_ok = bos >= 0 && eos >= 0;
      for (const char* sym : {"n", "i", "3", "h", "ao", "3"}) {
        const int v = map_id(sym);
        if (v < 0) {
          ids_ok = false;
        } else {
          ids.push_back(v);
        }
      }
      CHECK(ids_ok);
      if (ids_ok) {
        ids.insert(ids.begin(), bos);
        ids.push_back(eos);
        auto audio = oa::tts::synthesizePhonemeIds(ids, opts);
        CHECK(audio.ok());
        if (audio.ok()) {
          const auto& buf = audio.value();
          std::cout << "test_tts: synthesized " << buf.num_samples() << " samples ("
                    << static_cast<double>(buf.num_samples()) / buf.sample_rate()
                    << " s) at " << buf.sample_rate() << " Hz" << std::endl;
          CHECK(buf.sample_rate() == 22050);
          CHECK(buf.num_channels() == 1);
          CHECK(buf.num_samples() > 22050 * 0.2);   // audible, not degenerate
          CHECK(buf.num_samples() < 22050 * 5.0);   // sane duration for 6 phones
          double energy = 0.0;
          bool clean = true;
          for (std::size_t i = 0; i < buf.num_samples(); ++i) {
            const float v = buf.data()[i];
            CHECK(!std::isnan(v));
            if (std::isnan(v)) {
              clean = false;
            }
            energy += static_cast<double>(v) * v;
          }
          CHECK(clean);
          const double rms = std::sqrt(energy / buf.num_samples());
          CHECK(rms > 0.01);  // actual sound, not silence
          std::cout << "test_tts: rms " << rms << std::endl;
        }

        // ── Text entry end to end (TASK-278): 你好 through the real G2P ──
        auto text_audio = oa::tts::synthesize("\u4f60\u597d", opts);
        CHECK(text_audio.ok());
        if (text_audio.ok()) {
          const auto& buf = text_audio.value();
          const double secs =
              static_cast<double>(buf.num_samples()) / buf.sample_rate();
          std::cout << "test_tts: synthesize(你好) -> " << secs << " s @ "
                    << buf.sample_rate() << " Hz" << std::endl;
          CHECK(buf.sample_rate() == 22050);
          CHECK(secs > 0.3 && secs < 2.0);  // two syllables, frozen bounds
          double energy2 = 0.0;
          for (std::size_t i = 0; i < buf.num_samples(); ++i) {
            const float v = buf.data()[i];
            CHECK(!std::isnan(v));
            energy2 += static_cast<double>(v) * v;
          }
          CHECK(std::sqrt(energy2 / buf.num_samples()) > 0.02);
        }

        // Multi-pronunciation phrase over the real lexicon (银行 yin2hang2).
        auto bank_audio = oa::tts::synthesize("\u94f6\u884c", opts);
        CHECK(bank_audio.ok());

        // OOV text stays an explicit error.
        auto oov_audio = oa::tts::synthesize("hello", opts);
        CHECK(!oov_audio.ok());
        CHECK(oov_audio.status().message().find("no lexicon entry") != std::string::npos);
      }
      std::cout << "test_tts: real voice suite OK" << std::endl;
      return g_failures ? 1 : 0;
    }
    std::cout << "test_tts: OPENAUDIO_TTS_MODEL_DIR not set, real voice skipped" << std::endl;
  }

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_tts OK\n";
  return 0;
}
