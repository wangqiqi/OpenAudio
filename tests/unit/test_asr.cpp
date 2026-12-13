#include <oa/asr/asr.hpp>
#include <oa/audiocodecs/io.hpp>

#include <algorithm>
#include <cstdlib>
#include <cstring>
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
    std::cout << "test_asr: OPENAUDIO_ASR_MODEL_DIR not set, skipping" << std::endl;
    return 0;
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
    // produces exactly the one-shot transcript (same model, same clip).
    CHECK(first.value().text == second.value().text);
    CHECK(first.value().text == transcript.text);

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