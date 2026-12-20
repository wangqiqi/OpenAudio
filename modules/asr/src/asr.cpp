#include <oa/asr/asr.hpp>
#include <oa/dnn/bundle.hpp>
#include <oa/dnn/dnn.hpp>
#include <oa/core/log.hpp>

#include "moonshine.hpp"
#include "transcript.hpp"
#include "whisper.hpp"
#include "sherpa.hpp"

#include <limits>

namespace oa {
namespace asr {
namespace {

// Family split (SPRINT-26 ADR): whisper inference lives in whisper.hpp /
// whisper.cpp behind the whisper_transcribe facade; route B transcript
// assembly lives in transcript.hpp / transcript.cpp; moonshine/sherpa keep
// their own files. This shell owns MANIFEST admission, session loading and
// family dispatch only.

// The whisper token containers (kLanguageTokens, kBeginSuppressTokens)
// moved into whisper.cpp with the family pipeline.



// Transcript assembly (build_transcript, snap_segment_words) lives in
// transcript.hpp / transcript.cpp.

}  // namespace

// ─────────────────────────────────────────────────────────────────────────────
// Recognizer: load the model once, transcribe many clips
// ─────────────────────────────────────────────────────────────────────────────

struct Recognizer::Impl {
  Options options;
  /// bundle architecture switch (MANIFEST `architecture = moonshine` routes to
  /// the moonshine path, `sherpa-zipformer-transducer` to the sherpa path;
  /// everything else stays on the whisper pipeline).
  bool moonshine = false;
  bool sherpa = false;
  dnn::Session encoder;
  dnn::Session decoder;
  /// Optional decoder_with_past_model.onnx session (loaded only when
  /// Options.kv_cache is set). When present, decode feeds one token at a time
  /// through this session, reusing cached attention key/values.
  dnn::Session decoder_past;
  bool decoder_past_ready = false;
  BPETokenizer tokenizer;
  bool tokenizer_ready = false;
  /// Moonshine path sessions/tokenizer (encoder_model.ort +
  /// decoder_model_merged.ort + tokenizer.bin).
  dnn::Session ms_encoder;
  dnn::Session ms_decoder;
  MoonshineTokenizer ms_tokenizer;
  /// sherpa-onnx transducer path sessions/tokenizer (encoder/decoder/joiner
  /// int8 ONNX + tokens.txt; filenames come from the bundle MANIFEST).
  dnn::Session sh_encoder;
  dnn::Session sh_decoder;
  dnn::Session sh_joiner;
  SherpaTokenizer sh_tokenizer;

  /// Run the full pipeline (preprocess -> encode -> greedy decode -> tokenize)
  /// on one clip, reusing the already-loaded sessions and tokenizer.
  StatusOr<Transcript> run(const AudioBuffer& audio) {
    if (sherpa) {
      return sherpa_transcribe(sh_encoder, sh_decoder, sh_joiner, sh_tokenizer, audio);
    }
    if (moonshine) {
      // vadNeural expects the bundle directory (silero_vad.onnx + MANIFEST);
      // the moonshine MANIFEST doubles as the VAD bundle manifest (MIT).
      return moonshine_transcribe(ms_encoder, ms_decoder, ms_tokenizer, audio, options.model_path);
    }
    // whisper family behind the facade: preprocess -> prefix -> greedy/KV
    // decode -> route B assembly (transcript.cpp). A null decoder_past /
    // tokenizer keeps the same fallbacks as before the split.
    return whisper_transcribe(encoder, decoder,
                              decoder_past_ready ? &decoder_past : nullptr,
                              tokenizer_ready ? &tokenizer : nullptr,
                              options.language, audio);
  }
};

Recognizer::Recognizer() = default;

Recognizer::~Recognizer() = default;

Recognizer::Recognizer(Recognizer&& other) noexcept : impl_(std::move(other.impl_)) {}

Recognizer& Recognizer::operator=(Recognizer&& other) noexcept {
  if (this != &other) {
    impl_ = std::move(other.impl_);
  }
  return *this;
}

StatusOr<Recognizer> Recognizer::create(const Options& options) {
  if (options.model_path.empty()) {
    return Status::error(StatusCode::InvalidArg, "asr: model_path is empty");
  }

  // MANIFEST admission (TASK-270/271): a present MANIFEST must pass the
  // license policy (fail-closed); a missing MANIFEST keeps legacy bundle
  // directories working, with the degradation visible in the log.
  auto manifest = dnn::loadBundleManifest(options.model_path);
  if (manifest.ok()) {
    if (auto v = dnn::validateBundle(manifest.value()); !v.ok()) {
      return Status::error(StatusCode::InvalidArg, "asr: " + v.message());
    }
  } else {
    log_line(LogLevel::Info, "asr: no MANIFEST in " + options.model_path +
                                 " — legacy bundle, license validation skipped");
  }

  // Bundle architecture routing: `architecture = moonshine` selects the
  // moonshine path (raw-waveform encoder + merged cache-branch decoder +
  // tokenizer.bin); every other bundle stays on the whisper pipeline.
  const bool is_moonshine =
      manifest.ok() && manifest.value().get("architecture") == "moonshine";
  if (is_moonshine) {
    if (options.kv_cache) {
      log_line(LogLevel::Warning,
               "asr: kv_cache is a whisper-bundle option; ignored for moonshine bundles");
    }
    auto impl = std::make_unique<Impl>();
    impl->options = options;
    impl->moonshine = true;

    auto enc_backend = dnn::createBackend("onnxruntime");
    if (!enc_backend) {
      return Status::error(StatusCode::BackendError,
                           "asr: failed to create ORT backend (moonshine encoder)");
    }
    impl->ms_encoder = dnn::Session(std::move(enc_backend));
    if (auto st = impl->ms_encoder.load(options.model_path + "/encoder_model.ort"); !st.ok()) {
      return Status::error(StatusCode::BackendError,
                           "asr: failed to load moonshine encoder: " + options.model_path);
    }
    auto dec_backend = dnn::createBackend("onnxruntime");
    if (!dec_backend) {
      return Status::error(StatusCode::BackendError,
                           "asr: failed to create ORT backend (moonshine decoder)");
    }
    impl->ms_decoder = dnn::Session(std::move(dec_backend));
    if (auto st = impl->ms_decoder.load(options.model_path + "/decoder_model_merged.ort");
        !st.ok()) {
      return Status::error(StatusCode::BackendError,
                           "asr: failed to load moonshine decoder: " + options.model_path);
    }
    if (auto st = impl->ms_tokenizer.load(options.model_path + "/tokenizer.bin"); !st.ok()) {
      return Status::error(StatusCode::BackendError, "asr: " + st.message());
    }

    Recognizer recognizer;
    recognizer.impl_ = std::move(impl);
    return recognizer;
  }

  // `architecture = sherpa-zipformer-transducer` selects the sherpa offline
  // transducer path: encoder/decoder/joiner int8 ONNX sessions + tokens.txt,
  // with filenames declared in the MANIFEST (a bundle must be self-describing
  // — sherpa-onnx releases carry epoch-tagged names).
  const bool is_sherpa = manifest.ok() &&
                         manifest.value().get("architecture") ==
                             "sherpa-zipformer-transducer";
  if (is_sherpa) {
    const auto& mf = manifest.value();
    const std::string encoder_file = mf.get("encoder");
    const std::string decoder_file = mf.get("decoder");
    const std::string joiner_file = mf.get("joiner");
    const std::string tokens_file = mf.get("tokens");
    if (encoder_file.empty() || decoder_file.empty() || joiner_file.empty() ||
        tokens_file.empty()) {
      return Status::error(StatusCode::InvalidArg,
                           "asr: sherpa bundle MANIFEST must declare encoder, "
                           "decoder, joiner and tokens file names: " +
                               options.model_path);
    }

    auto impl = std::make_unique<Impl>();
    impl->options = options;
    impl->sherpa = true;

    auto load_session = [&](dnn::Session& session, const std::string& file,
                            const char* what) -> Status {
      auto backend = dnn::createBackend("onnxruntime");
      if (!backend) {
        return Status::error(StatusCode::BackendError,
                             std::string("asr: failed to create ORT backend (sherpa ") +
                                 what + ")");
      }
      session = dnn::Session(std::move(backend));
      auto st = session.load(options.model_path + "/" + file);
      if (!st.ok()) {
        return Status::error(StatusCode::BackendError,
                             std::string("asr: failed to load sherpa ") + what +
                                 ": " + file);
      }
      return Status::OK();
    };
    if (auto st = load_session(impl->sh_encoder, encoder_file, "encoder"); !st.ok()) {
      return st;
    }
    if (auto st = load_session(impl->sh_decoder, decoder_file, "decoder"); !st.ok()) {
      return st;
    }
    if (auto st = load_session(impl->sh_joiner, joiner_file, "joiner"); !st.ok()) {
      return st;
    }
    if (auto st = impl->sh_tokenizer.load(options.model_path + "/" + tokens_file);
        !st.ok()) {
      return Status::error(StatusCode::BackendError, "asr: " + st.message());
    }

    Recognizer recognizer;
    recognizer.impl_ = std::move(impl);
    return recognizer;
  }

  auto impl = std::make_unique<Impl>();
  impl->options = options;

  auto encoder_backend = dnn::createBackend("onnxruntime");
  if (!encoder_backend) {
    return Status::error(StatusCode::BackendError, "asr: failed to create ORT backend");
  }
  impl->encoder = dnn::Session(std::move(encoder_backend));
  const std::string encoder_path = options.model_path + "/encoder_model.onnx";
  auto load_status = impl->encoder.load(encoder_path);
  if (!load_status.ok()) {
    return Status::error(StatusCode::BackendError, "asr: failed to load encoder: " + encoder_path);
  }

  auto decoder_backend = dnn::createBackend("onnxruntime");
  if (!decoder_backend) {
    return Status::error(StatusCode::BackendError, "asr: failed to create decoder backend");
  }
  impl->decoder = dnn::Session(std::move(decoder_backend));
  const std::string decoder_path = options.model_path + "/decoder_model.onnx";
  load_status = impl->decoder.load(decoder_path);
  if (!load_status.ok()) {
    return Status::error(StatusCode::BackendError, "asr: failed to load decoder: " + decoder_path);
  }

  // Optional KV-cache decoder (opt-in). Loading decoder_with_past_model.onnx
  // costs extra model-load time, so it is only loaded when the caller sets
  // Options.kv_cache — avoiding a regression for one-shot use.
  if (options.kv_cache) {
    auto past_backend = dnn::createBackend("onnxruntime");
    if (!past_backend) {
      return Status::error(StatusCode::BackendError,
                           "asr: failed to create decoder_with_past backend");
    }
    impl->decoder_past = dnn::Session(std::move(past_backend));
    const std::string past_path = options.model_path + "/decoder_with_past_model.onnx";
    load_status = impl->decoder_past.load(past_path);
    if (!load_status.ok()) {
      return Status::error(StatusCode::BackendError,
                           "asr: failed to load decoder_with_past: " + past_path);
    }
    impl->decoder_past_ready = true;
  }

  // Tokenizer load is non-fatal: when vocab.json is missing/unreadable the
  // recognizer still transcribes and falls back to a token-count placeholder.
  impl->tokenizer_ready =
      impl->tokenizer.load(options.model_path + "/vocab.json",
                           options.model_path + "/merges.txt");

  Recognizer recognizer;
  recognizer.impl_ = std::move(impl);
  return recognizer;
}

StatusOr<Transcript> Recognizer::transcribe(const AudioBuffer& audio) {
  if (!impl_) {
    return Status::error(StatusCode::InvalidArg,
                         "asr: recognizer is not initialized (use Recognizer::create)");
  }
  if (audio.num_samples() == 0) {
    return Status::error(StatusCode::InvalidArg, "asr: empty audio buffer");
  }
  return impl_->run(audio);
}

// ─────────────────────────────────────────────────────────────────────────────
// Public API: transcribe (one-shot convenience wrapper over Recognizer)
// ─────────────────────────────────────────────────────────────────────────────

StatusOr<Transcript> transcribe(const AudioBuffer& audio, const Options& options) {
  auto recognizer = Recognizer::create(options);
  if (!recognizer.ok()) {
    return recognizer.status();
  }
  return recognizer.value().transcribe(audio);
}

}  // namespace asr
}  // namespace oa