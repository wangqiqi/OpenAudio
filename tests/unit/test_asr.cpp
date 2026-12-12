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

  std::cout << "test_asr OK" << std::endl;
  return 0;
}