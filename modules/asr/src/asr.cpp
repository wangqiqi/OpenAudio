#include <oa/asr/asr.hpp>
#include <oa/analysis/analysis.hpp>
#include <oa/dnn/bundle.hpp>
#include <oa/dnn/dnn.hpp>
#include <oa/core/log.hpp>

#include "moonshine.hpp"
#include "sherpa.hpp"
#include "whisper_decode.hpp"
#include "whisper_frontend.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cerrno>
#include <cstdlib>
#include <limits>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace oa {
namespace asr {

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
    // preprocessAudio also hands back the mono 16 kHz clip so the energy-VAD
    // refinement below reuses it instead of resampling the audio again (S-14).
    AudioBuffer mono_16k;
    auto mel_result = preprocessAudio(audio, &mono_16k);
    if (!mel_result.ok()) {
      return Status::error(StatusCode::InvalidArg, "asr: audio preprocessing failed");
    }
    const auto& mel = mel_result.value();

    auto encoder_outputs = encoder.run({mel});
    if (!encoder_outputs.ok()) {
      return Status::error(StatusCode::BackendError,
                           "asr: encoder run failed: " + encoder_outputs.status().message());
    }
    if (encoder_outputs->empty() || encoder_outputs->at(0).data.empty()) {
      return Status::error(StatusCode::BackendError, "asr: encoder returned no hidden states");
    }
    const auto& encoder_hidden = encoder_outputs->front();

    std::vector<int> prefix = {kStartOfTranscript};
    const std::string lang = options.language.empty() ? "en" : options.language;
    auto lang_it = kLanguageTokens.find(lang);
    if (lang_it != kLanguageTokens.end()) {
      prefix.push_back(lang_it->second);
    } else {
      // Silent "en" fallback made language typos unobservable (S-3);
      // behaviour is unchanged, the degradation is now visible.
      log_line(LogLevel::Warning,
               "asr: unknown language '" + lang + "' — falling back to 'en'");
      prefix.push_back(kLanguageTokens.at("en"));
    }
    prefix.push_back(kTranscribe);
    // Timestamp tokens stay enabled (no kNoTimestamps in the prefix): the
    // decode may emit timestamp boundaries, and build_transcript turns them
    // into segment/word times. The model can still emit kNoTimestamps, which
    // collapses the transcript into one full-clip segment.

    // Opt-in KV-cache path: prefill + one-token-at-a-time with-past decode.
    // Produces the identical token sequence as the default full-prefix decode.
    auto tokens_result =
        decoder_past_ready
            ? greedyDecodeKV(decoder, decoder_past, encoder_hidden, prefix, 128)
            : greedyDecode(decoder, encoder_hidden, prefix, 128);
    if (!tokens_result.ok()) {
      return Status::error(StatusCode::BackendError, "asr: decoding failed");
    }
    const auto& decoded_tokens = tokens_result.value();

    const double total_seconds = static_cast<double>(audio.num_frames()) /
                                 static_cast<double>(audio.sample_rate());

    // Route B word-edge refinement (TASK-280): snap the character-weighted
    // word edges onto nearby frame-energy valleys. A VAD/valley failure is
    // a refinement gap, not a transcription failure — the transcript stays
    // character-weighted and the degradation is visible in the log.
    std::optional<analysis::VadResult> vad;
    {
      // mono_16k was produced by preprocessAudio above (S-14) — no second
      // resample. It is already mono at 16 kHz, so vadEnergy runs on it directly.
      if (mono_16k.num_samples() > 0) {
        auto energy = analysis::vadEnergy(mono_16k);
        if (energy.ok()) {
          vad.emplace(std::move(energy.value()));
        } else {
          log_line(LogLevel::Info,
                   "asr: energy VAD failed (" + energy.status().message() +
                       ") — word edges stay character-weighted");
        }
      }
    }

    Transcript result = build_transcript(decoded_tokens, total_seconds,
                                         tokenizer_ready ? &tokenizer : nullptr,
                                         vad ? &vad.value() : nullptr);
    if (!tokenizer_ready) {
      // Tokenizer fallback: keep the old token-count placeholder, no times.
      result.segments.clear();
      result.words.clear();
      result.text = "decoded " + std::to_string(decoded_tokens.size()) + " tokens";
    }
    return result;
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

  // MANIFEST admission (TASK-270/271, FB-3): fail-closed by default — a
  // bundle directory without a MANIFEST is rejected, matching the admission of
  // `analysis::NeuralVad`, `tts`, and `StreamingRecognizer`. Legacy whisper
  // bundles that predate the scheme (e.g. whisper-tiny-timestamped) may opt in
  // via `Options::allow_legacy`; the degradation is then made visible in the log.
  auto manifest = dnn::loadBundleManifest(options.model_path);
  if (manifest.ok()) {
    if (auto v = dnn::validateBundle(manifest.value()); !v.ok()) {
      return Status::error(StatusCode::InvalidArg, "asr: " + v.message());
    }
  } else if (options.allow_legacy) {
    log_line(LogLevel::Warning, "asr: no MANIFEST in " + options.model_path +
                                   " — legacy bundle admitted via allow_legacy, "
                                   "license validation skipped");
  } else {
    return Status::error(
        StatusCode::InvalidArg,
        "asr: no MANIFEST in " + options.model_path +
            " — bundle needs a MANIFEST for license admission (set "
            "Options::allow_legacy for a trusted pre-MANIFEST bundle)");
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

    auto enc_backend = dnn::createBackend(options.backend.empty() ? "onnxruntime" : options.backend);
    if (!enc_backend) {
      return Status::error(StatusCode::BackendError,
                           "asr: failed to create ORT backend (moonshine encoder)");
    }
    impl->ms_encoder = dnn::Session(std::move(enc_backend));
    if (auto st = impl->ms_encoder.load(options.model_path + "/encoder_model.ort"); !st.ok()) {
      return Status::error(StatusCode::BackendError,
                           "asr: failed to load moonshine encoder: " + options.model_path);
    }
    auto dec_backend = dnn::createBackend(options.backend.empty() ? "onnxruntime" : options.backend);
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
    // Resolve each declared file against the bundle dir through the manifest's
    // path check (FB-5) — a crafted MANIFEST must not be able to point at files
    // outside the bundle via "../" or an absolute path.
    auto resolve = [&](const char* key, std::string& out) -> Status {
      auto path = mf.resolveInBundle(options.model_path, key);
      if (!path.ok()) {
        return Status::error(StatusCode::InvalidArg, "asr: " + path.status().message());
      }
      out = path.value();
      return Status::OK();
    };
    std::string encoder_file, decoder_file, joiner_file, tokens_file;
    if (auto st = resolve("encoder", encoder_file); !st.ok()) {
      return st;
    }
    if (auto st = resolve("decoder", decoder_file); !st.ok()) {
      return st;
    }
    if (auto st = resolve("joiner", joiner_file); !st.ok()) {
      return st;
    }
    if (auto st = resolve("tokens", tokens_file); !st.ok()) {
      return st;
    }

    auto impl = std::make_unique<Impl>();
    impl->options = options;
    impl->sherpa = true;

    auto load_session = [&](dnn::Session& session, const std::string& path,
                            const char* what) -> Status {
      auto backend = dnn::createBackend(options.backend.empty() ? "onnxruntime" : options.backend);
      if (!backend) {
        return Status::error(StatusCode::BackendError,
                             std::string("asr: failed to create ORT backend (sherpa ") +
                                 what + ")");
      }
      session = dnn::Session(std::move(backend));
      auto st = session.load(path);
      if (!st.ok()) {
        return Status::error(StatusCode::BackendError,
                             std::string("asr: failed to load sherpa ") + what +
                                 ": " + path);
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
    if (auto st = impl->sh_tokenizer.load(tokens_file); !st.ok()) {
      return Status::error(StatusCode::BackendError, "asr: " + st.message());
    }

    Recognizer recognizer;
    recognizer.impl_ = std::move(impl);
    return recognizer;
  }

  auto impl = std::make_unique<Impl>();
  impl->options = options;

  auto encoder_backend = dnn::createBackend(options.backend.empty() ? "onnxruntime" : options.backend);
  if (!encoder_backend) {
    return Status::error(StatusCode::BackendError, "asr: failed to create ORT backend");
  }
  impl->encoder = dnn::Session(std::move(encoder_backend));
  const std::string encoder_path = options.model_path + "/encoder_model.onnx";
  auto load_status = impl->encoder.load(encoder_path);
  if (!load_status.ok()) {
    return Status::error(StatusCode::BackendError, "asr: failed to load encoder: " + encoder_path);
  }

  auto decoder_backend = dnn::createBackend(options.backend.empty() ? "onnxruntime" : options.backend);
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
    auto past_backend = dnn::createBackend(options.backend.empty() ? "onnxruntime" : options.backend);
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