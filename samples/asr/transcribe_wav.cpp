// transcribe_wav — transcribe a WAV file with whisper-tiny through oa::asr.
//
// Builds an oa::asr::Recognizer so the model loads once and every transcribe()
// call reuses it — a batch of clips pays the load a single time, not once per
// clip. Timings printed below are illustrative and machine-dependent.
//
// oa::asr talks to oa::dnn, which runs the ONNX Runtime backend. Point this
// sample at a whisper-tiny ONNX bundle: a directory holding encoder_model.onnx
// and decoder_model.onnx. Give it as the second argument, or set
// OPENAUDIO_ASR_MODEL_DIR.
//
//   ./transcribe_wav [input.wav] [model_dir]
//
// Defaults: samples/testdata/speech/sample-speech-short.wav and
// $OPENAUDIO_ASR_MODEL_DIR. The model bundle is never shipped with the
// library (see research/decisions/dnn-real-models.md); download whisper-tiny
// and export it to ONNX first.

#include <oa/asr/asr.hpp>
#include <oa/audiocodecs/io.hpp>

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
  std::string wav_path =
      (argc > 1) ? argv[1]
                 : std::string(OA_TESTDATA_DIR) + "/speech/sample-speech-short.wav";

  std::string model_dir;
  if (argc > 2) {
    model_dir = argv[2];
  } else if (const char* env = std::getenv("OPENAUDIO_ASR_MODEL_DIR")) {
    model_dir = env;
  }

  if (model_dir.empty()) {
    std::cerr << "transcribe_wav: no model bundle.\n"
              << "  usage: transcribe_wav [input.wav] [model_dir]\n"
              << "  or set OPENAUDIO_ASR_MODEL_DIR to a directory holding\n"
              << "  encoder_model.onnx and decoder_model.onnx (whisper-tiny).\n";
    return 1;
  }

  auto audio = oa::audiocodecs::read(wav_path);
  if (!audio.ok()) {
    std::cerr << "transcribe_wav: failed to read '" << wav_path << "': "
              << audio.status().message() << "\n";
    return 1;
  }

  std::cout << "transcribe_wav: model = " << model_dir << "\n"
            << "transcribe_wav: audio  = " << wav_path << "\n";

  oa::asr::Options options;
  options.model_path = model_dir;
  options.language = "en";

  // Build the recognizer once — this is the only step that loads the model
  // (encoder + decoder + tokenizer). Keep it alive and call transcribe() per
  // clip to amortize that load; a one-shot asr::transcribe() pays it again on
  // every call.
  auto load_start = std::chrono::steady_clock::now();
  auto recognizer = oa::asr::Recognizer::create(options);
  auto load_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now() - load_start).count();
  if (!recognizer.ok()) {
    std::cerr << "transcribe_wav: failed to load recognizer: "
              << recognizer.status().message() << "\n";
    return 1;
  }
  std::cout << "transcribe_wav: loaded model in " << load_ms << " ms (one-time)\n";

  // Transcribe with the already-loaded model.
  auto run_start = std::chrono::steady_clock::now();
  auto result = recognizer.value().transcribe(audio.value());
  auto run_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - run_start).count();
  if (!result.ok()) {
    std::cerr << "transcribe_wav: transcription failed: "
              << result.status().message() << "\n";
    return 1;
  }

  std::cout << "transcript (" << run_ms << " ms): " << result.value().text << "\n";
  return 0;
}