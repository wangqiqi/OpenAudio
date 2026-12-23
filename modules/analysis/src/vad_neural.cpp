// Neural VAD (silero-vad v5 ONNX) through the oa::dnn compat layer. The
// model is an external bundle (silero_vad.onnx + MANIFEST, MIT); nothing is
// vendored. Streaming signature: input [1, chunk] float, state [2, 1, 128]
// float, sr scalar int64 -> output [1, 1] float, stateN [2, 1, 128].

#include <oa/analysis/analysis.hpp>

#include <cmath>  // std::lround (frame math) — do not remove; transitively pulled before TASK-350
#include <oa/dnn/bundle.hpp>
#include <oa/dsp/mono.hpp>
#include <oa/dsp/resample.hpp>

#include "internal.hpp"

#include <algorithm>

namespace oa {
namespace analysis {
namespace {

constexpr int kStateElems = 2 * 1 * 128;

/// Trailing-sample context the caller must prepend to each chunk (the v5
/// ONNX export relies on it; the official Python wrapper keeps the same
/// ring). 64 samples @16 kHz, 32 @8 kHz.
int context_samples(int sample_rate) { return sample_rate == 8000 ? 32 : 64; }

dnn::Tensor zeros_state() {
  dnn::Tensor t;
  t.type = dnn::DataType::Float32;
  t.shape = {2, 1, 128};
  t.data.assign(static_cast<std::size_t>(kStateElems), 0.0f);
  return t;
}

dnn::Tensor sr_scalar(int rate) {
  dnn::Tensor t;
  t.type = dnn::DataType::Int64;
  t.shape = {};
  t.i64_data = {static_cast<std::int64_t>(rate)};
  return t;
}

}  // namespace

StatusOr<NeuralVad> NeuralVad::create(const NeuralVadOptions& opt) {
  // Bundle admission: MANIFEST must be present and license-clean (the model
  // is an external asset, so unlike the asr legacy path there is no
  // MANIFEST-less fallback).
  auto manifest = dnn::loadBundleManifest(opt.model_path);
  if (!manifest.ok()) {
    return Status::error(StatusCode::IoError,
                         "vad: " + manifest.status().message() +
                             " (bundle needs silero_vad.onnx + MANIFEST)");
  }
  if (auto v = dnn::validateBundle(manifest.value()); !v.ok()) {
    return Status::error(StatusCode::InvalidArg, "vad: " + v.message());
  }

  auto backend = dnn::createBackend(opt.backend.empty() ? "onnxruntime" : opt.backend);
  if (!backend) {
    return Status::error(StatusCode::BackendError, "vad: failed to create backend");
  }
  dnn::Session session(std::move(backend));
  const std::string model = opt.model_path + "/silero_vad.onnx";
  if (auto st = session.load(model); !st.ok()) {
    return Status::error(StatusCode::BackendError, "vad: failed to load " + model);
  }
  return adopt(std::move(session), opt);
}

StatusOr<NeuralVad> NeuralVad::adopt(dnn::Session session, const NeuralVadOptions& opt) {
  if (opt.sample_rate != 16000 && opt.sample_rate != 8000) {
    return Status::error(StatusCode::InvalidArg, "vad: sample_rate must be 8000 or 16000");
  }
  if (opt.chunk_samples <= 0) {
    return Status::error(StatusCode::InvalidArg, "vad: chunk_samples must be positive");
  }
  if (!session.valid()) {
    return Status::error(StatusCode::BackendError, "vad: invalid session");
  }
  NeuralVad vad;
  vad.session_ = std::move(session);
  vad.opt_ = opt;
  vad.state_ = zeros_state();
  vad.sr_ = sr_scalar(opt.sample_rate);
  vad.context_.assign(static_cast<std::size_t>(context_samples(opt.sample_rate)), 0.0f);
  return vad;
}

StatusOr<float> NeuralVad::feed(const AudioBuffer& chunk) {
  if (!session_.valid()) {
    return Status::error(StatusCode::BackendError,
                         "vad: empty handle (use NeuralVad::create/adopt)");
  }
  if (static_cast<std::int64_t>(chunk.num_samples()) != opt_.chunk_samples) {
    return Status::error(StatusCode::InvalidArg,
                         "vad: chunk must be exactly " + std::to_string(opt_.chunk_samples) +
                             " samples (got " + std::to_string(chunk.num_samples()) + ")");
  }
  if (chunk.num_channels() != 1) {
    return Status::error(StatusCode::InvalidArg, "vad: chunk must be mono");
  }
  if (chunk.sample_rate() != opt_.sample_rate) {
    return Status::error(StatusCode::InvalidArg, "vad: chunk sample rate mismatch");
  }

  dnn::Tensor in;
  in.type = dnn::DataType::Float32;
  // v5 export contract: the graph sees [context (64/32), current chunk]; the
  // context ring then keeps the chunk's own tail for the next call.
  const std::size_t ctx = context_.size();
  in.shape = {1, static_cast<std::int64_t>(ctx + chunk.num_samples())};
  in.data.reserve(ctx + chunk.num_samples());
  in.data.insert(in.data.end(), context_.begin(), context_.end());
  in.data.insert(in.data.end(), chunk.data(), chunk.data() + chunk.num_samples());
  context_.assign(chunk.data() + chunk.num_samples() - ctx, chunk.data() + chunk.num_samples());

  auto out = session_.run({in, state_, sr_});
  if (!out.ok()) {
    return Status::error(StatusCode::BackendError,
                         "vad: run failed: " + out.status().message());
  }
  const auto& outs = out.value();
  if (outs.size() < 2) {
    return Status::error(StatusCode::BackendError,
                         "vad: model returned too few outputs (expected prob + state)");
  }
  // Identify by shape, not position: the probability is the scalar-rank
  // output ([1, 1] on this export), the recurrent state is the [2, ?, 128]
  // tensor. Exports have shipped both orders.
  const dnn::Tensor* prob_out = nullptr;
  const dnn::Tensor* state_out = nullptr;
  for (const auto& t : outs) {
    if (t.numel() == 1 && t.data.size() == 1) {
      prob_out = &t;
    } else if (t.numel() == kStateElems && t.data.size() == static_cast<std::size_t>(kStateElems)) {
      state_out = &t;
    }
  }
  if (prob_out == nullptr || state_out == nullptr) {
    return Status::error(StatusCode::BackendError,
                         "vad: model outputs do not match the silero signature "
                         "(expected one scalar prob + one [2,1,128] state)");
  }
  const float prob = std::clamp(prob_out->data[0], 0.0f, 1.0f);
  state_ = *state_out;  // carry the recurrent state into the next chunk
  ++chunks_;
  return prob;
}

std::vector<TimeSegment> neuralSegments(const std::vector<float>& speech_prob,
                                        int chunk_samples, int sample_rate, float threshold,
                                        int min_speech_chunks, int pad_chunks) {
  std::vector<bool> mask(speech_prob.size());
  for (std::size_t i = 0; i < speech_prob.size(); ++i) {
    mask[i] = speech_prob[i] >= threshold;
  }
  return internal::segments_from_mask(mask, min_speech_chunks, pad_chunks, chunk_samples,
                                      chunk_samples, sample_rate);
}

StatusOr<NeuralVadResult> vadNeural(const AudioBuffer& input, const NeuralVadOptions& opt) {
  // Prepare mono audio at the option rate.
  AudioBuffer prepared;
  if (input.sample_rate() != opt.sample_rate) {
    auto rs = dsp::resample(input, opt.sample_rate);
    if (!rs.ok()) {
      return Status::error(StatusCode::InvalidArg, "vad: resample failed");
    }
    prepared = std::move(rs.value());
  } else {
    prepared = input.clone();
  }
  if (prepared.num_channels() > 1) {
    const auto mono = dsp::mix_to_mono(prepared);
    AudioFormat fmt;
    fmt.sample_rate = prepared.sample_rate();
    fmt.num_channels = 1;
    AudioBuffer m(static_cast<int>(mono.size()), fmt);
    std::copy(mono.begin(), mono.end(), m.data());
    prepared = std::move(m);
  }

  auto vad = NeuralVad::create(opt);
  if (!vad.ok()) {
    return vad.status();
  }

  NeuralVadResult result;
  result.chunk_samples = opt.chunk_samples;
  result.sample_rate = opt.sample_rate;

  AudioFormat fmt;
  fmt.sample_rate = opt.sample_rate;
  fmt.num_channels = 1;
  const int total = prepared.num_samples();
  for (int pos = 0; pos < total; pos += opt.chunk_samples) {
    const int take = std::min(opt.chunk_samples, total - pos);
    AudioBuffer chunk(opt.chunk_samples, fmt);  // zero-padded tail
    std::copy(prepared.data() + pos, prepared.data() + pos + take, chunk.data());
    auto prob = vad.value().feed(chunk);
    if (!prob.ok()) {
      return prob.status();
    }
    result.speech_prob.push_back(prob.value());
  }

  // Smoothed decision: mean probability over a trailing window (default
  // 0.5 s, zero-padded like the moonshine-voice probability window) so that
  // inter-word dips do not chop continuous speech into fragments.
  const int smooth_window = std::max(
      1, static_cast<int>(std::lround(0.5 * opt.sample_rate /
                                      static_cast<double>(opt.chunk_samples))));
  std::vector<bool> mask(result.speech_prob.size());
  double acc = 0.0;
  std::size_t lo = 0;
  for (std::size_t i = 0; i < result.speech_prob.size(); ++i) {
    acc += result.speech_prob[i];
    if (i - lo + 1 > static_cast<std::size_t>(smooth_window)) {
      acc -= result.speech_prob[lo];
      ++lo;
    }
    mask[i] = (acc / static_cast<double>(i - lo + 1)) > opt.speech_threshold;
  }
  // The mask is already the smoothed decision: threshold passthrough at 1.0f.
  std::vector<float> gate_mask(mask.begin(), mask.end());
  result.segments = neuralSegments(gate_mask, opt.chunk_samples, opt.sample_rate, 1.0f,
                                   opt.min_speech_chunks, opt.pad_chunks);
  return result;
}

}  // namespace analysis
}  // namespace oa
