// Streaming sherpa-onnx transducer ASR path (oa::asr::StreamingRecognizer,
// TASK-275). Reference semantics mirror the upstream sherpa-onnx v2 online
// zipformer2 transducer recognizer: whole windows of chunk_size fbank frames
// run through the stateful encoder once chunk_shift new frames are ready,
// and the greedy decoder/joiner loop consumes every emitted encoder frame
// (4x subsampled: 40 ms per frame) — one token per frame at most, with
// <unk> treated as blank. The zipformer2 encoder state (cached key/val1/
// val2/nonlin_attn/conv1/conv2 per layer + embed_states + processed_lens)
// is initialized from the graph-declared shapes and fed back every window.

#include <oa/asr/asr.hpp>
#include <oa/dnn/bundle.hpp>
#include <oa/dnn/dnn.hpp>
#include <oa/core/log.hpp>
#include <oa/dsp/mono.hpp>
#include <oa/dsp/resample.hpp>

#include "kaldi_fbank.h"
#include "sherpa.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace oa {
namespace asr {
namespace {

namespace kf = kaldi_fbank;

constexpr std::int64_t kBlankId = 0;   // <blk>
constexpr std::int64_t kUnkId = 2;     // <unk>: a logit argmax of 2 is dropped
constexpr int kSubsamplingFactor = 4;  // encoder frames per fbank frames
constexpr double kOutFrameSeconds =
    kSubsamplingFactor * 0.01;         // 40 ms per encoder frame

std::string trim_ws_stream(const std::string& s) {
  const auto is_ws = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
  std::size_t b = 0, e = s.size();
  while (b < e && is_ws(s[b])) ++b;
  while (e > b && is_ws(s[e - 1])) --e;
  return s.substr(b, e - b);
}

std::vector<float> prepare_waveform_stream(const AudioBuffer& audio) {
  AudioBuffer prepared;
  if (audio.sample_rate() != kf::kSampleRate) {
    auto rs = dsp::resample(audio, kf::kSampleRate);
    if (!rs.ok()) {
      return {};
    }
    prepared = std::move(rs.value());
  } else {
    prepared = audio.clone();
  }
  if (prepared.num_channels() > 1) {
    return dsp::mix_to_mono(prepared);
  }
  return std::vector<float>(prepared.data(), prepared.data() + prepared.num_samples());
}

/// tokens → text; "▁" (U+2581) marks word starts and becomes a space.
std::string decode_tokens_stream(const SherpaTokenizer& tokenizer,
                                 const std::vector<std::int64_t>& ids) {
  return trim_ws_stream(tokenizer.decode(ids));
}

/// Emitted tokens + their encoder-frame stamps → Transcript (one full-clip
/// segment; words grouped on ▁-prefixed pieces, timed from the frame stamps).
Transcript assemble_stream(const SherpaTokenizer& tokenizer,
                           const std::vector<std::int64_t>& tokens,
                           const std::vector<std::int64_t>& token_frames,
                           double total_seconds) {
  Transcript result;
  Segment seg;
  seg.start = 0.0;
  seg.end = total_seconds;
  seg.text = decode_tokens_stream(tokenizer, tokens);

  // Group word pieces: a token starting with "▁" begins a new word.
  struct Piece {
    std::string text;
    std::int64_t first_frame = 0;
    std::int64_t last_frame = 0;
  };
  std::vector<Piece> words;
  for (std::size_t i = 0; i < tokens.size(); ++i) {
    const std::string piece = tokenizer.decode({tokens[i]});
    const auto is_u2581 = [](const std::string& s, std::size_t off) {
      return off + 3 <= s.size() && static_cast<std::uint8_t>(s[off]) == 0xE2 &&
             static_cast<std::uint8_t>(s[off + 1]) == 0x96 &&
             static_cast<std::uint8_t>(s[off + 2]) == 0x81;
    };
    const bool starts_word = is_u2581(piece, 0);
    if (starts_word || words.empty()) {
      words.push_back(Piece{piece, token_frames[i], token_frames[i]});
    } else {
      words.back().text += piece;
      words.back().last_frame = token_frames[i];
    }
  }

  for (Piece& w : words) {
    // Strip the ▁ marker (0xE2 0x96 0x81) and trim.
    std::string& text = w.text;
    if (!text.empty() && static_cast<std::uint8_t>(text[0]) == 0xE2) {
      text.erase(0, 3);
    }
    text = trim_ws_stream(text);
    if (text.empty()) {
      continue;
    }
    Word out_w;
    out_w.text = std::move(text);
    out_w.start = static_cast<double>(w.first_frame) * kOutFrameSeconds;
    out_w.end = (static_cast<double>(w.last_frame) + 1.0) * kOutFrameSeconds;
    if (out_w.end > seg.end) {
      out_w.end = seg.end;
    }
    seg.words.push_back(out_w);
    result.words.push_back(seg.words.back());
  }

  result.text = seg.text;
  result.segments.push_back(std::move(seg));
  return result;
}

}  // namespace

struct StreamingRecognizer::Impl {
  Options options;
  dnn::Session encoder;
  dnn::Session decoder;
  dnn::Session joiner;
  SherpaTokenizer tokenizer;
  kf::KaldiFbank fbank;
  kf::StreamingFbank features{fbank};
  std::deque<std::vector<float>> frames;  // emitted fbank frames, in order

  std::int64_t chunk_size = 0;  // encoder window in fbank frames (meta "T")
  std::int64_t chunk_shift = 0;  // new frames per window (meta "decode_chunk_len")
  std::vector<dnn::Tensor> enc_states;       // zero init, fed back every window
  std::size_t enc_state_count = 0;           // inputs after "x"

  std::int64_t processed_frames = 0;  // fbank frames already consumed by windows
  std::int64_t out_frames = 0;        // encoder frames consumed so far (timestamps)
  std::vector<std::int64_t> tokens;
  std::vector<std::int64_t> token_frames;
  bool finished = false;
  Transcript final_result;
  bool final_valid = false;
  // Set when reset() could not re-initialize the encoder state from the graph.
  // reset() is void (a stable public signature), so a failed re-init is surfaced
  // here and reported by the next acceptWaveform/partial/finish call rather
  // than being silently swallowed (S-12).
  Status reset_error;

  /// Window geometry and per-layer state shapes come from the loaded graph:
  /// chunk_size/chunk_shift from the ONNX custom metadata ("T",
  /// "decode_chunk_len"), the state tensors from inputInfo (everything after
  /// "x", zero-initialized).
  Status initFromGraph() {
    auto meta = encoder.metadata();
    if (!meta.ok()) {
      return Status::error(StatusCode::BackendError,
                           "sherpa-stream: encoder metadata unavailable: " + meta.status().message());
    }
    auto lookup = [&](const char* key, std::int64_t* out) -> Status {
      for (const auto& kv : meta.value()) {
        if (kv.first == key) {
          char* end = nullptr;
          const long long v = std::strtoll(kv.second.c_str(), &end, 10);
          if (end == kv.second.c_str() || *end != '\0') {
            return Status::error(StatusCode::BackendError,
                                 std::string("sherpa-stream: bad metadata ") + key + " = " +
                                     kv.second);
          }
          *out = v;
          return Status::OK();
        }
      }
      return Status::error(StatusCode::BackendError,
                           std::string("sherpa-stream: encoder metadata missing '") + key +
                               "' (not a sherpa streaming zipformer encoder?)");
    };
    if (auto st = lookup("T", &chunk_size); !st.ok()) {
      return st;
    }
    if (auto st = lookup("decode_chunk_len", &chunk_shift); !st.ok()) {
      return st;
    }
    if (chunk_size <= 0 || chunk_shift <= 0 || chunk_shift > chunk_size) {
      return Status::error(StatusCode::BackendError, "sherpa-stream: bad window metadata");
    }

    auto inputs = encoder.inputInfo();
    if (!inputs.ok()) {
      return Status::error(StatusCode::BackendError,
                           "sherpa-stream: encoder inputInfo unavailable: " +
                               inputs.status().message());
    }
    if (inputs->empty() || inputs->at(0).name != "x") {
      return Status::error(StatusCode::BackendError,
                           "sherpa-stream: encoder graph does not start with 'x'");
    }
    enc_states.clear();
    for (std::size_t i = 1; i < inputs->size(); ++i) {
      dnn::Tensor zero;
      zero.type = inputs->at(i).type;
      zero.shape.reserve(inputs->at(i).shape.size());
      for (std::int64_t d : inputs->at(i).shape) {
        // The zipformer2 export declares the batch axis as dynamic; this
        // recognizer is single-stream, so every dynamic axis runs at 1.
        zero.shape.push_back(d < 0 ? 1 : d);
      }
      const std::size_t n = zero.numel();
      if (zero.type == dnn::DataType::Int64) {
        zero.i64_data.assign(n, 0);
      } else {
        zero.data.assign(n, 0.0f);
      }
      enc_states.push_back(std::move(zero));
    }
    enc_state_count = enc_states.size();
    if (enc_state_count == 0) {
      return Status::error(StatusCode::BackendError,
                           "sherpa-stream: encoder graph carries no state inputs");
    }
    return Status::OK();
  }

  /// Decode windows while at least one is ready: the upstream IsReady gate
  /// (processed + chunk_size < frames_ready) then a window assembled from
  /// [processed, processed + chunk_size) with zero frames past the end.
  Status runWindows(bool final_flush) {
    const std::int64_t total = features.framesEmitted();
    auto ready = [&]() {
      return final_flush ? processed_frames < total
                         : processed_frames + chunk_size < total;
    };
    while (ready()) {
      dnn::Tensor x;
      x.type = dnn::DataType::Float32;
      x.shape = {1, chunk_size, kf::kFeatDim};
      x.data.assign(static_cast<std::size_t>(chunk_size) * kf::kFeatDim, 0.0f);
      for (std::int64_t i = 0; i < chunk_size; ++i) {
        const std::int64_t idx = processed_frames + i;
        if (idx >= total) {
          break;  // zero padding past the end (final tail window)
        }
        const auto& frame = frames[static_cast<std::size_t>(idx)];
        std::copy(frame.begin(), frame.end(),
                  x.data.begin() + static_cast<std::ptrdiff_t>(i) * kf::kFeatDim);
      }

      std::vector<dnn::Tensor> inputs;
      inputs.reserve(1 + enc_states.size());
      inputs.push_back(std::move(x));
      inputs.insert(inputs.end(), enc_states.begin(), enc_states.end());

      auto out = encoder.run(inputs);
      if (!out.ok()) {
        return Status::error(StatusCode::BackendError,
                             "sherpa-stream: encoder run failed: " + out.status().message());
      }
      if (out->empty() || out->at(0).data.empty() || out->at(0).shape.size() < 3 ||
          out->size() < 1 + enc_states.size()) {
        return Status::error(StatusCode::BackendError,
                             "sherpa-stream: encoder returned too few outputs");
      }
      // outputs[0] = encoder_out; outputs[1..] = new states (same order).
      for (std::size_t i = 0; i < enc_states.size(); ++i) {
        enc_states[i] = out->at(1 + i);
      }

      const std::int64_t window_frames = out->at(0).shape[1];
      if (auto st = decodeWindow(out->at(0), window_frames); !st.ok()) {
        return st;
      }
      processed_frames += chunk_shift;
      out_frames += window_frames;
    }
    return Status::OK();
  }

  /// Greedy transducer decode over one window's encoder frames: one token
  /// per frame at most, <unk> treated as blank (upstream semantics).
  Status decodeWindow(const dnn::Tensor& enc_out, std::int64_t window_frames) {
    const std::size_t hidden = static_cast<std::size_t>(enc_out.shape[2]);
    const float* base = enc_out.data.data();
    // The prediction network sees the last two emitted tokens (blanks pad a
    // fresh or single-token history).
    std::vector<std::int64_t> context = {kBlankId, kBlankId};
    if (!tokens.empty()) {
      context[0] = tokens.size() >= 2 ? tokens[tokens.size() - 2] : kBlankId;
      context[1] = tokens.back();
    }
    for (std::int64_t t = 0; t < window_frames; ++t) {
      dnn::Tensor y;
      y.type = dnn::DataType::Int64;
      y.shape = {1, 2};
      y.i64_data = context;

      dnn::Tensor enc;
      enc.type = dnn::DataType::Float32;
      enc.shape = {1, static_cast<std::int64_t>(hidden)};
      const float* frame = base + static_cast<std::size_t>(t) * hidden;
      enc.data.assign(frame, frame + hidden);

      auto dec_out = decoder.run({y});
      if (!dec_out.ok() || dec_out->empty() || dec_out->at(0).data.empty()) {
        return Status::error(StatusCode::BackendError, "sherpa-stream: decoder run failed");
      }
      auto logits = joiner.run({enc, dec_out->at(0)});
      if (!logits.ok() || logits->empty() || logits->at(0).data.empty()) {
        return Status::error(StatusCode::BackendError, "sherpa-stream: joiner run failed");
      }
      const auto& logit = logits->at(0);
      int best = 0;
      float best_val = -std::numeric_limits<float>::max();
      for (std::size_t i = 0; i < logit.data.size(); ++i) {
        if (logit.data[i] > best_val) {
          best_val = logit.data[i];
          best = static_cast<int>(i);
        }
      }
      if (best == static_cast<int>(kBlankId) || best == static_cast<int>(kUnkId)) {
        continue;
      }
      tokens.push_back(best);
      token_frames.push_back(out_frames + t);
      context = {context[1], best};
    }
    return Status::OK();
  }
};

StreamingRecognizer::StreamingRecognizer() = default;

StreamingRecognizer::~StreamingRecognizer() = default;

StreamingRecognizer::StreamingRecognizer(StreamingRecognizer&& other) noexcept
    : impl_(std::move(other.impl_)) {}

StreamingRecognizer& StreamingRecognizer::operator=(StreamingRecognizer&& other) noexcept {
  if (this != &other) {
    impl_ = std::move(other.impl_);
  }
  return *this;
}

StatusOr<StreamingRecognizer> StreamingRecognizer::create(const Options& options) {
  if (options.model_path.empty()) {
    return Status::error(StatusCode::InvalidArg, "sherpa-stream: model_path is empty");
  }
  auto manifest = dnn::loadBundleManifest(options.model_path);
  if (!manifest.ok()) {
    return Status::error(StatusCode::InvalidArg,
                         "sherpa-stream: streaming bundles require a MANIFEST: " +
                             options.model_path);
  }
  if (auto v = dnn::validateBundle(manifest.value()); !v.ok()) {
    return Status::error(StatusCode::InvalidArg, "sherpa-stream: " + v.message());
  }
  if (manifest.value().get("architecture") != "sherpa-zipformer-streaming") {
    return Status::error(StatusCode::InvalidArg,
                         "sherpa-stream: MANIFEST architecture must be "
                         "sherpa-zipformer-streaming, got '" +
                             manifest.value().get("architecture") + "'");
  }
  const auto& mf = manifest.value();
  // Resolve each declared file against the bundle dir through the manifest's
  // path check (FB-5) — a crafted MANIFEST must not escape the bundle dir.
  auto resolve = [&](const char* key, std::string& out) -> Status {
    auto path = mf.resolveInBundle(options.model_path, key);
    if (!path.ok()) {
      return Status::error(StatusCode::InvalidArg, "sherpa-stream: " + path.status().message());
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

  auto load_session = [&](dnn::Session& session, const std::string& path,
                          const char* what) -> Status {
    auto backend = dnn::createBackend(options.backend.empty() ? "onnxruntime" : options.backend);
    if (!backend) {
      return Status::error(StatusCode::BackendError,
                           std::string("sherpa-stream: failed to create backend (") + what + ")");
    }
    session = dnn::Session(std::move(backend));
    auto st = session.load(path);
    if (!st.ok()) {
      return Status::error(StatusCode::BackendError,
                           std::string("sherpa-stream: failed to load ") + what + ": " + path);
    }
    return Status::OK();
  };
  if (auto st = load_session(impl->encoder, encoder_file, "encoder"); !st.ok()) {
    return st;
  }
  if (auto st = load_session(impl->decoder, decoder_file, "decoder"); !st.ok()) {
    return st;
  }
  if (auto st = load_session(impl->joiner, joiner_file, "joiner"); !st.ok()) {
    return st;
  }
  if (auto st = impl->tokenizer.load(tokens_file); !st.ok()) {
    return Status::error(StatusCode::BackendError, "sherpa-stream: " + st.message());
  }
  if (auto st = impl->initFromGraph(); !st.ok()) {
    return st;
  }

  StreamingRecognizer recognizer;
  recognizer.impl_ = std::move(impl);
  return recognizer;
}

Status StreamingRecognizer::acceptWaveform(const AudioBuffer& chunk) {
  if (!impl_) {
    return Status::error(StatusCode::InvalidArg,
                         "sherpa-stream: recognizer is not initialized (use create)");
  }
  if (impl_->finished) {
    return Status::error(StatusCode::InvalidArg,
                         "sherpa-stream: recognizer is finished (call reset() first)");
  }
  if (!impl_->reset_error.ok()) {
    return impl_->reset_error;
  }
  if (chunk.num_samples() == 0) {
    return Status::OK();
  }
  const std::vector<float> wave = prepare_waveform_stream(chunk);
  if (wave.empty()) {
    return Status::error(StatusCode::InvalidArg, "sherpa-stream: unresamplable chunk");
  }
  impl_->features.accept(wave.data(), wave.size());
  while (impl_->features.frameReady()) {
    std::vector<float> frame;
    impl_->features.popFrame(frame);
    impl_->frames.push_back(std::move(frame));
  }
  return impl_->runWindows(/*final_flush=*/false);
}

StatusOr<Transcript> StreamingRecognizer::partial() const {
  if (!impl_) {
    return Status::error(StatusCode::InvalidArg,
                         "sherpa-stream: recognizer is not initialized (use create)");
  }
  if (!impl_->reset_error.ok()) {
    return impl_->reset_error;
  }
  const double total_seconds = static_cast<double>(impl_->features.framesEmitted()) *
                               0.01;
  return assemble_stream(impl_->tokenizer, impl_->tokens, impl_->token_frames,
                         total_seconds);
}

StatusOr<Transcript> StreamingRecognizer::finish() {
  if (!impl_) {
    return Status::error(StatusCode::InvalidArg,
                         "sherpa-stream: recognizer is not initialized (use create)");
  }
  if (!impl_->reset_error.ok()) {
    return impl_->reset_error;
  }
  if (impl_->final_valid) {
    return impl_->final_result;  // idempotent
  }
  impl_->features.flush();
  while (impl_->features.frameReady()) {
    std::vector<float> frame;
    impl_->features.popFrame(frame);
    impl_->frames.push_back(std::move(frame));
  }
  // Windows gated as usual, then the zero-padded tail window (past-window
  // frames are zeros; without it the last chunk_shift-1 worth of audio
  // would never reach the decoder).
  if (auto st = impl_->runWindows(/*final_flush=*/false); !st.ok()) {
    return st;
  }
  if (auto st = impl_->runWindows(/*final_flush=*/true); !st.ok()) {
    return st;
  }
  const double total_seconds = static_cast<double>(impl_->features.framesEmitted()) * 0.01;
  impl_->final_result =
      assemble_stream(impl_->tokenizer, impl_->tokens, impl_->token_frames, total_seconds);
  impl_->final_valid = true;
  impl_->finished = true;
  return impl_->final_result;
}

void StreamingRecognizer::reset() {
  if (!impl_) {
    return;
  }
  impl_->features.clear();
  impl_->frames.clear();
  impl_->processed_frames = 0;
  impl_->out_frames = 0;
  impl_->tokens.clear();
  impl_->token_frames.clear();
  impl_->finished = false;
  impl_->final_valid = false;
  impl_->final_result = Transcript{};
  // Re-zero the encoder states; if this fails the recognizer is in an unknown
  // state, so remember it and let the next call report it (reset() is void).
  if (auto st = impl_->initFromGraph(); !st.ok()) {
    impl_->reset_error = Status::error(StatusCode::BackendError,
                                       "sherpa-stream: reset failed to re-init encoder state: " +
                                           st.message());
  } else {
    impl_->reset_error = Status();
  }
}

}  // namespace asr
}  // namespace oa
