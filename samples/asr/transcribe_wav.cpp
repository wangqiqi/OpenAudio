// transcribe_wav — transcribe a WAV file with whisper-tiny through oa::asr.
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

  auto result = oa::asr::transcribe(audio.value(), options);
  if (!result.ok()) {
    std::cerr << "transcribe_wav: transcription failed: "
              << result.status().message() << "\n";
    return 1;
  }

  std::cout << "transcript: " << result.value().text << "\n";
  return 0;
}