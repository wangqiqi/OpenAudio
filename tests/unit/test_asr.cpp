#include <oa/asr/asr.hpp>
#include <oa/audiocodecs/io.hpp>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

// Simple CHECK macro (match existing test style)
#define CHECK(expr) \
  do { \
    if (!(expr)) { \
      std::cerr << "FAIL: " #expr " at " << __FILE__ << ":" << __LINE__ << std::endl; \
      return 1; \
    } \
  } while (0)

namespace {

// Get model path from environment or skip test
std::string get_model_path() {
  const char* env = std::getenv("OPENAUDIO_ASR_MODEL_DIR");
  if (env && std::strlen(env) > 0) {
    return std::string(env);
  }
  // The moonshine suite reuses this test binary against a moonshine bundle
  // (architecture=moonshine MANIFEST routes Recognizer::create internally).
  env = std::getenv("OPENAUDIO_MOONSHINE_MODEL_DIR");
  if (env && std::strlen(env) > 0) {
    return std::string(env);
  }
  // The sherpa-offline suite likewise points at a
  // architecture=sherpa-zipformer-transducer bundle (TASK-274).
  env = std::getenv("OPENAUDIO_SHERPA_MODEL_DIR");
  if (env && std::strlen(env) > 0) {
    return std::string(env);
  }
  return "";
}

// Get test audio path
std::string get_test_audio_path() {
  return std::string(OA_TESTDATA_DIR) + "/speech/sample-speech-short.wav";
}

}  // namespace

int main() {
  std::cout << "test_asr: starting" << std::endl;

  // No-model branches (review-2026-12.md S-11): with no model installed the
  // load must fail as a Status — never throw or abort — in every build
  // configuration (no backend linked, ORT linked without the model files).
  {
    oa::AudioBuffer silence(1600, oa::AudioFormat{16000, 1});
    oa::asr::Options no_model;
    no_model.model_path = "/nonexistent/openaudio-asr-model";
    auto one_shot = oa::asr::transcribe(silence, no_model);
    CHECK(!one_shot.ok());
    CHECK(!one_shot.status().message().empty());
    auto create_result = oa::asr::Recognizer::create(no_model);
    CHECK(!create_result.ok());
    oa::asr::Recognizer uninitialized;
    auto uninit = uninitialized.transcribe(silence);
    CHECK(uninit.status().code() == oa::StatusCode::InvalidArg);
  }

  // Check if model is available
  std::string model_path = get_model_path();
  if (model_path.empty()) {
    // MANIFEST admission (TASK-270/271) is checked before any backend work,
    // so the fail-closed branch is deterministic even without ORT.
    {
      const std::string bad_dir = "oa_test_asr_bundle_bad";
      std::filesystem::create_directories(bad_dir);
      {
        std::ofstream ofs(bad_dir + "/MANIFEST");
        ofs << "schema_version = 1\nname = sneaky\nlicense = GPL-3.0-only\n";
      }
      oa::asr::Options bad_license;
      bad_license.model_path = bad_dir;
      auto rejected = oa::asr::Recognizer::create(bad_license);
      CHECK(!rejected.ok());
      std::cout << "reject msg: " << rejected.status().message() << std::endl;
      CHECK(rejected.status().message().find("allowlist") != std::string::npos);
      std::filesystem::remove_all(bad_dir);
    }
    std::cout << "test_asr: OPENAUDIO_ASR_MODEL_DIR not set, skipping" << std::endl;
    return 0;
  }

  // ── sherpa-zipformer-transducer bundle (TASK-274) ────────────────────────
  // The MANIFEST architecture key routes Recognizer::create to the sherpa
  // path; the assertions then follow the bundle's own test_wavs ground truth
  // (LibriSpeech clip 1089-134686-0001, greedy decoding is deterministic).
  {
    const std::string manifest_path = model_path + "/MANIFEST";
    std::ifstream mf(manifest_path);
    std::string manifest_text((std::istreambuf_iterator<char>(mf)),
                              std::istreambuf_iterator<char>());
    if (manifest_text.find("sherpa-zipformer-transducer") != std::string::npos) {
      // MANIFEST-routed but a model file missing must fail with the file name.
      {
        const std::string broken_dir = "oa_test_asr_sherpa_broken";
        std::filesystem::create_directories(broken_dir);
        {
          std::ofstream ofs(broken_dir + "/MANIFEST");
          ofs << "schema_version = 1\nname = broken-sherpa\nlicense = Apache-2.0\n"
                 "architecture = sherpa-zipformer-transducer\n"
                 "encoder = missing-encoder.onnx\ndecoder = missing-decoder.onnx\n"
                 "joiner = missing-joiner.onnx\ntokens = missing-tokens.txt\n";
        }
        oa::asr::Options broken;
        broken.model_path = broken_dir;
        auto rejected = oa::asr::Recognizer::create(broken);
        CHECK(!rejected.ok());
        std::cout << "test_asr: broken sherpa bundle msg: "
                  << rejected.status().message() << std::endl;
        CHECK(rejected.status().message().find("sherpa") != std::string::npos);
        std::filesystem::remove_all(broken_dir);
      }

      const std::string wav_path = model_path + "/test_wavs/0.wav";
      auto sherpa_audio = oa::audiocodecs::read(wav_path);
      if (!sherpa_audio.ok()) {
        std::cerr << "test_asr: failed to read " << wav_path << ": "
                  << sherpa_audio.status().message() << std::endl;
        return 1;
      }

      oa::asr::Options sherpa_options;
      sherpa_options.model_path = model_path;
      auto sherpa_result = oa::asr::transcribe(sherpa_audio.value(), sherpa_options);
      if (!sherpa_result.ok()) {
        std::cerr << "test_asr: sherpa transcription failed: "
                  << sherpa_result.status().message() << std::endl;
        return 1;
      }
      const auto& sherpa = sherpa_result.value();
      std::cout << "test_asr: sherpa transcript: " << sherpa.text << std::endl;

      const std::string expected =
          "AFTER EARLY NIGHTFALL THE YELLOW LAMPS WOULD LIGHT UP HERE AND "
          "THERE THE SQUALID QUARTER OF THE BROTHELS";
      std::string sherpa_upper = sherpa.text;
      std::transform(sherpa_upper.begin(), sherpa_upper.end(),
                     sherpa_upper.begin(), ::toupper);
      if (sherpa_upper != expected) {
        std::cerr << "test_asr: sherpa transcript mismatch\n  got:      "
                  << sherpa.text << "\n  expected: " << expected << std::endl;
        return 1;
      }

      // Structure: one full-clip segment, words non-empty and monotonic.
      const double sherpa_secs =
          static_cast<double>(sherpa_audio.value().num_frames()) /
          static_cast<double>(sherpa_audio.value().sample_rate());
      CHECK(sherpa.segments.size() == 1);
      CHECK(!sherpa.words.empty());
      CHECK(sherpa.segments[0].start == 0.0);
      CHECK(sherpa.segments[0].end <= sherpa_secs + 1e-6);
      for (std::size_t i = 0; i < sherpa.words.size(); ++i) {
        CHECK(sherpa.words[i].end >= sherpa.words[i].start);
        if (i > 0) {
          CHECK(sherpa.words[i].start >= sherpa.words[i - 1].start);
        }
      }
      CHECK(sherpa.words.front().start < 2.0);
      CHECK(sherpa.words.back().end > 0.5 * sherpa_secs);

      // Reusable recognizer: deterministic across calls, identical text.
      auto sherpa_rec = oa::asr::Recognizer::create(sherpa_options);
      CHECK(sherpa_rec.ok());
      auto s1 = sherpa_rec.value().transcribe(sherpa_audio.value());
      auto s2 = sherpa_rec.value().transcribe(sherpa_audio.value());
      CHECK(s1.ok() && s2.ok());
      CHECK(s1.value().text == sherpa.text);
      CHECK(s2.value().text == sherpa.text);
      CHECK(s1.value().words.size() == sherpa.words.size());

      std::cout << "test_asr: sherpa suite OK" << std::endl;
      return 0;
    }
  }

  // Check if model files exist
  std::string encoder_path = model_path + "/encoder_model.onnx";
  std::string decoder_path = model_path + "/decoder_model.onnx";
  
  // Try to load audio
  std::string audio_path = get_test_audio_path();
  auto audio_result = oa::audiocodecs::read(audio_path);
  if (!audio_result.ok()) {
    std::cerr << "test_asr: failed to read test audio: " << audio_result.status().message() << std::endl;
    return 1;
  }
  const auto& audio = audio_result.value();

  // Run transcription
  oa::asr::Options options;
  options.model_path = model_path;
  options.language = "en";

  auto result = oa::asr::transcribe(audio, options);
  if (!result.ok()) {
    std::cerr << "test_asr: transcription failed: " << result.status().message() << std::endl;
    return 1;
  }

  const auto& transcript = result.value();
  std::cout << "test_asr: transcript: " << transcript.text << std::endl;

  // Basic sanity checks
  CHECK(!transcript.text.empty());

  // ── Timestamp structure (TASK-271): monotonic segments/words, sane cover ──
  const double audio_secs = static_cast<double>(audio.num_frames()) /
                            static_cast<double>(audio.sample_rate());
  CHECK(!transcript.segments.empty());
  CHECK(!transcript.words.empty());
  for (std::size_t i = 0; i < transcript.segments.size(); ++i) {
    const auto& s = transcript.segments[i];
    CHECK(s.end >= s.start);
    if (i > 0) {
      CHECK(s.start >= transcript.segments[i - 1].start);
    }
  }
  for (std::size_t i = 0; i < transcript.words.size(); ++i) {
    CHECK(transcript.words[i].end >= transcript.words[i].start);
    if (i > 0) {
      CHECK(transcript.words[i].start >= transcript.words[i - 1].start);
    }
  }
  CHECK(transcript.segments.front().start < 2.0);
  CHECK(transcript.segments.back().end <= audio_secs + 1.0);
  CHECK(transcript.segments.back().end > 0.3 * audio_secs);
  
  // The test audio says "This sample voice recording is used for testing speech
  // recognition systems." (see samples/testdata/speech/sample-speech-transcript.txt).
  // With the pinned whisper-tiny bundle greedy decoding is deterministic, so a
  // missing keyword means the preprocessing/decode pipeline regressed — fail loudly.
  std::string lower_text = transcript.text;
  std::transform(lower_text.begin(), lower_text.end(), lower_text.begin(), ::tolower);

  bool found_keyword = lower_text.find("sample") != std::string::npos ||
                       lower_text.find("voice") != std::string::npos ||
                       lower_text.find("recording") != std::string::npos ||
                       lower_text.find("testing") != std::string::npos;

  if (!found_keyword) {
    std::cerr << "test_asr: transcript missing expected keywords: " << transcript.text << std::endl;
  }
  CHECK(found_keyword);

  // ── Recognizer: load the model once, transcribe many clips ───────────────
  // The reusable path amortizes the one-time model load across calls. Verify it
  // agrees with the one-shot result above, is deterministic across repeated
  // calls on the same recognizer, and still hits the expected keyword.
  {
    auto recognizer = oa::asr::Recognizer::create(options);
    if (!recognizer.ok()) {
      std::cerr << "test_asr: Recognizer::create failed: "
                << recognizer.status().message() << std::endl;
      return 1;
    }

    auto first = recognizer.value().transcribe(audio);
    auto second = recognizer.value().transcribe(audio);
    if (!first.ok() || !second.ok()) {
      std::cerr << "test_asr: Recognizer::transcribe failed" << std::endl;
      return 1;
    }

    std::cout << "test_asr: recognizer transcript: " << first.value().text << std::endl;

    // Repeated calls on one recognizer are deterministic, and the reusable path
    // produces exactly the one-shot transcript (same model, same clip) —
    // including the timestamp structure.
    CHECK(first.value().text == second.value().text);
    CHECK(first.value().text == transcript.text);
    CHECK(first.value().segments.size() == transcript.segments.size());
    CHECK(first.value().words.size() == transcript.words.size());

    std::string r_lower = first.value().text;
    std::transform(r_lower.begin(), r_lower.end(), r_lower.begin(), ::tolower);
    bool r_keyword = r_lower.find("sample") != std::string::npos ||
                     r_lower.find("voice") != std::string::npos ||
                     r_lower.find("recording") != std::string::npos ||
                     r_lower.find("testing") != std::string::npos;
    CHECK(r_keyword);
  }

  // ── KV-cache decoder: opt-in, byte-identical to the default path ──────────
  // The with-past decoder feeds one token at a time, reusing cached attention
  // key/values. It must produce the exact same transcript as the default
  // full-prefix decode (verified against a numpy + ORT reference during the
  // SPRINT-08 spike).
  {
    oa::asr::Options kv_options = options;
    kv_options.kv_cache = true;
    auto recognizer = oa::asr::Recognizer::create(kv_options);
    if (!recognizer.ok()) {
      std::cerr << "test_asr: KV-cache Recognizer::create failed: "
                << recognizer.status().message() << std::endl;
      return 1;
    }

    auto kv = recognizer.value().transcribe(audio);
    if (!kv.ok()) {
      std::cerr << "test_asr: KV-cache Recognizer::transcribe failed" << std::endl;
      return 1;
    }

    std::cout << "test_asr: kv-cache transcript: " << kv.value().text << std::endl;

    // The KV-cache path must be byte-identical to the default transcript.
    CHECK(kv.value().text == transcript.text);

    std::string kv_lower = kv.value().text;
    std::transform(kv_lower.begin(), kv_lower.end(), kv_lower.begin(), ::tolower);
    bool kv_keyword = kv_lower.find("sample") != std::string::npos ||
                      kv_lower.find("voice") != std::string::npos ||
                      kv_lower.find("recording") != std::string::npos ||
                      kv_lower.find("testing") != std::string::npos;
    CHECK(kv_keyword);
  }

  // ── Error paths: empty recognizer and missing model_path ─────────────────
  // Pin the documented contract: a default-constructed recognizer has no model
  // loaded and returns an error on transcribe; create() rejects an empty path.
  {
    oa::asr::Recognizer empty;
    CHECK(!empty.transcribe(audio).ok());

    oa::asr::Options bad;  // model_path left empty
    CHECK(!oa::asr::Recognizer::create(bad).ok());
  }

  std::cout << "test_asr OK" << std::endl;
  return 0;
}