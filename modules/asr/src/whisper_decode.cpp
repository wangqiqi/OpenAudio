// Whisper decode + transcript assembly (S-1 split out of asr.cpp). Pure
// structural move: BPETokenizer, the token constants, greedy decode and
// build_transcript are byte-for-byte the whisper path that used to live in
// the asr.cpp anonymous namespace, pinned by oa_test_golden / oa_test_asr.

#include "whisper_decode.hpp"
#include "transcript_util.hpp"

#include <oa/analysis/analysis.hpp>
#include <oa/core/log.hpp>

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <numeric>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace oa {
namespace asr {
namespace {

// --- decode-internal helpers (single TU; not in the header) ---

constexpr int kVocabSize = 51865;

bool is_timestamp_token(int id) {
  return id >= kTimestampBegin && id <= kTimestampEnd && id != kNoTimestamps;
}

double timestamp_seconds(int id) {
  return static_cast<double>(id - kTimestampBegin) * 0.02;
}

// whisper-tiny has 4 decoder layers; the with-past decoder caches one
// self-attention key/value pair per layer (plus fixed encoder cross-attention
// key/values). A different whisper size would need this adjusted.
constexpr int kDecoderLayers = 4;

// Tokens to suppress at the beginning (from config.json begin_suppress_tokens)
std::unordered_set<int> kBeginSuppressTokens = {220, 50257};

/// Argmax over the final position of a decoder logits tensor `[1, seq, vocab]`.
/// `suppress_first` skips `begin_suppress_tokens` (used only on the first
/// generated step, matching HF generate's handling).
int argmaxLastToken(const dnn::Tensor& logits, bool suppress_first) {
  // Vocab dimension comes from the tensor, not the whisper-tiny constant:
  // a differently exported model with a smaller last axis used to make the
  // fixed-stride read walk past the buffer (review-2026-12 S-2).
  if (logits.shape.empty() || logits.data.empty()) {
    return -1;
  }
  const std::size_t vocab = static_cast<std::size_t>(logits.shape.back());
  if (vocab == 0 || logits.data.size() % vocab != 0) {
    return -1;  // shape/data mismatch — caller reports the decode failure
  }
  const std::size_t seq_len = logits.data.size() / vocab;
  const float* last = logits.data.data() + (seq_len - 1) * vocab;
  int best = -1;
  float best_val = -std::numeric_limits<float>::max();
  for (std::size_t i = 0; i < vocab; ++i) {
    const int idx = static_cast<int>(i);
    if (suppress_first && kBeginSuppressTokens.count(idx)) continue;
    if (last[i] > best_val) {
      best_val = last[i];
      best = idx;
    }
  }
  return best;
}

// Energy-valley snapping radius (route B refinement, TASK-280). Same value and
// semantics as the annotator's --asr prefill (SPRINT-13): an internal word edge
// may move to the nearest frame-energy valley within this radius, keeping word
// order; the first/last edge of a segment stay anchored to the timestamp bounds.
constexpr double kSnapRadiusSec = 0.15;

/// Move a segment's internal word edges onto nearby frame-energy valleys
/// (no ground-truth alignment: this nudges the character-proportioned
/// estimates, it does not re-align them). Word order is preserved and the
/// segment bounds stay untouched; word spans remain gapless (word i's end
/// moves together with word i+1's start).
void snap_segment_words(Segment& seg, const analysis::VadResult& vad) {
  const std::size_t n = seg.words.size();
  if (n < 2) {
    return;
  }
  auto valleys = analysis::energyValleys(
      vad, analysis::TimeSegment{seg.start, seg.end});
  if (valleys.empty()) {
    return;
  }
  std::sort(valleys.begin(), valleys.end());

  // Edge points: b[0] = segment start (anchored), b[i] = word i's start,
  // b[n] = segment end (anchored).
  std::vector<double> b(n + 1);
  b[0] = seg.start;
  for (std::size_t i = 0; i < n; ++i) {
    b[i + 1] = seg.words[i].end;
  }

  for (std::size_t i = 1; i < n; ++i) {
    double best = b[i];
    double best_d = kSnapRadiusSec;
    for (const double v : valleys) {
      const double d = std::fabs(v - b[i]);
      if (d < best_d) {
        best_d = d;
        best = v;
      }
    }
    if (best != b[i] && best > b[i - 1]) {
      b[i] = best;
    }
  }
  for (std::size_t i = 1; i <= n; ++i) {
    if (b[i] < b[i - 1]) {
      b[i] = b[i - 1];
    }
  }

  for (std::size_t i = 0; i < n; ++i) {
    seg.words[i].start = b[i];
    seg.words[i].end = b[i + 1];
  }
}

}  // namespace

// --- public (module-private) decode / transcript entry points ---

StatusOr<std::vector<int>> greedyDecode(dnn::Session& decoder,
                                         const dnn::Tensor& encoder_hidden,
                                         const std::vector<int>& prefix,
                                         int max_tokens) {
  std::vector<int> tokens = prefix;
  
  for (int step = 0; step < max_tokens; ++step) {
    // Prepare decoder input: [1, seq_len] int64
    dnn::Tensor input_ids;
    input_ids.type = dnn::DataType::Int64;
    input_ids.shape = {1, static_cast<int64_t>(tokens.size())};
    input_ids.i64_data.reserve(tokens.size());
    for (int t : tokens) {
      input_ids.i64_data.push_back(static_cast<std::int64_t>(t));
    }

    // Run decoder
    auto outputs = decoder.run({input_ids, encoder_hidden});
    
    if (!outputs.ok()) {
      return Status::error(StatusCode::BackendError, "asr: decoder run failed: " + outputs.status().message());
    }
    if (outputs->empty()) {
      return Status::error(StatusCode::BackendError, "asr: decoder returned no outputs");
    }

    const auto& logits = outputs->front();
    if (logits.data.empty()) {
      return Status::error(StatusCode::BackendError, "asr: empty logits");
    }

    // Suppress begin_suppress_tokens only at the first generated step (matches
    // HF generate's begin_suppress_tokens handling).
    int next_token = argmaxLastToken(logits, step == 0);

    if (next_token == -1) {
      return Status::error(StatusCode::BackendError, "asr: no valid token after suppression");
    }

    tokens.push_back(next_token);

    // Stop conditions
    if (next_token == kEndOfText) {
      break;
    }
  }

  return tokens;
}

/// KV-cache greedy decode: prefill the full decoder over the prefix, then feed
/// one token at a time through `decoder_past` (decoder_with_past_model.onnx),
/// reusing the cached self-attention key/values. Produces the identical token
/// sequence as `greedyDecode` (verified against a numpy + ORT reference), but
/// each cached step processes a single token instead of the whole prefix.
StatusOr<std::vector<int>> greedyDecodeKV(dnn::Session& decoder,
                                           dnn::Session& decoder_past,
                                           const dnn::Tensor& encoder_hidden,
                                           const std::vector<int>& prefix,
                                           int max_tokens) {
  // With-past model I/O names (whisper-tiny export, kDecoderLayers layers).
  // Order matches the graph: dnn::Session::run maps inputs[i] -> input_names[i].
  std::vector<std::string> input_names;
  input_names.reserve(1 + 4 * kDecoderLayers);
  input_names.push_back("input_ids");
  std::vector<std::string> output_names;
  output_names.reserve(1 + 2 * kDecoderLayers);
  output_names.push_back("logits");
  for (int l = 0; l < kDecoderLayers; ++l) {
    const std::string past = "past_key_values." + std::to_string(l);
    input_names.push_back(past + ".decoder.key");
    input_names.push_back(past + ".decoder.value");
    input_names.push_back(past + ".encoder.key");
    input_names.push_back(past + ".encoder.value");
    const std::string present = "present." + std::to_string(l);
    output_names.push_back(present + ".decoder.key");
    output_names.push_back(present + ".decoder.value");
  }

  // Prefill: full decoder over the prefix -> first logits + all present K/V.
  dnn::Tensor input_ids;
  input_ids.type = dnn::DataType::Int64;
  input_ids.shape = {1, static_cast<int64_t>(prefix.size())};
  input_ids.i64_data.reserve(prefix.size());
  for (int t : prefix) {
    input_ids.i64_data.push_back(static_cast<std::int64_t>(t));
  }

  auto prefill = decoder.run({input_ids, encoder_hidden});
  if (!prefill.ok()) {
    return Status::error(StatusCode::BackendError,
                         "asr: decoder prefill failed: " + prefill.status().message());
  }
  const auto& pre = prefill.value();
  if (pre.empty() || pre[0].data.empty()) {
    return Status::error(StatusCode::BackendError, "asr: empty logits");
  }

  std::vector<int> tokens = prefix;
  int next_token = argmaxLastToken(pre[0], /*suppress_first=*/true);
  if (next_token == -1) {
    return Status::error(StatusCode::BackendError, "asr: no valid token after suppression");
  }
  tokens.push_back(next_token);

  // Split the prefill's present.* outputs (per layer: decoder.key, decoder.value,
  // encoder.key, encoder.value) into decoder K/V (updated each step) and encoder
  // K/V (fixed — derived from encoder_hidden_states, constant across steps).
  if (pre.size() < static_cast<std::size_t>(1 + 4 * kDecoderLayers)) {
    // A differently exported decoder graph would index past its outputs.
    return Status::error(StatusCode::BackendError,
                         "asr: decoder prefill returned too few outputs for "
                         "KV split (expected 1 + 4*layers, got " +
                             std::to_string(pre.size()) + ")");
  }
  std::vector<dnn::Tensor> dec_kv(static_cast<std::size_t>(2 * kDecoderLayers));
  std::vector<dnn::Tensor> enc_kv(static_cast<std::size_t>(2 * kDecoderLayers));
  for (int l = 0; l < kDecoderLayers; ++l) {
    const std::size_t base = 1 + 4 * l;  // pre[0] is logits
    dec_kv[2 * l + 0] = pre[base + 0];
    dec_kv[2 * l + 1] = pre[base + 1];
    enc_kv[2 * l + 0] = pre[base + 2];
    enc_kv[2 * l + 1] = pre[base + 3];
  }

  if (next_token == kEndOfText) {
    return tokens;
  }

  // Cached steps: one token at a time through decoder_with_past.
  for (int step = 1; step < max_tokens; ++step) {
    dnn::Tensor last;
    last.type = dnn::DataType::Int64;
    last.shape = {1, 1};
    last.i64_data = {static_cast<std::int64_t>(tokens.back())};

    std::vector<dnn::Tensor> inputs;
    inputs.reserve(1 + 4 * kDecoderLayers);
    inputs.push_back(last);
    for (int l = 0; l < kDecoderLayers; ++l) {
      inputs.push_back(dec_kv[2 * l + 0]);
      inputs.push_back(dec_kv[2 * l + 1]);
      inputs.push_back(enc_kv[2 * l + 0]);
      inputs.push_back(enc_kv[2 * l + 1]);
    }

    auto out = decoder_past.run(inputs, input_names, output_names);
    if (!out.ok()) {
      return Status::error(StatusCode::BackendError,
                           "asr: decoder_with_past run failed: " + out.status().message());
    }
    const auto& o = out.value();
    if (o.empty() || o[0].data.empty()) {
      return Status::error(StatusCode::BackendError, "asr: empty logits");
    }

    // Update decoder K/V from the with-past present.* outputs (o[1..] are the
    // 2*kDecoderLayers decoder key/values, in layer order).
    if (o.size() < 1 + dec_kv.size()) {
      return Status::error(StatusCode::BackendError,
                           "asr: decoder_with_past returned too few outputs for "
                           "KV update (expected 1 + 2*layers, got " +
                               std::to_string(o.size()) + ")");
    }
    for (std::size_t i = 0; i < dec_kv.size(); ++i) {
      dec_kv[i] = o[1 + i];
    }

    next_token = argmaxLastToken(o[0], /*suppress_first=*/false);
    if (next_token == -1) {
      return Status::error(StatusCode::BackendError, "asr: no valid token after suppression");
    }
    tokens.push_back(next_token);

    if (next_token == kEndOfText) {
      break;
    }
  }

  return tokens;
}

// ─────────────────────────────────────────────────────────────────────────────
// Transcript assembly: timestamp tokens → segments, char-proportioned words
// ─────────────────────────────────────────────────────────────────────────────

/// Build a Transcript from decoded tokens. Segment bounds come from whisper
/// timestamp tokens ((id - 50314) * 0.02 s, clamped to the clip duration);
/// when the model suppresses timestamps the whole clip is one segment. Words
/// inside a segment split by whitespace with time distributed by character
/// proportion, then nudged onto nearby frame-energy valleys when `vad` is
/// provided (route B refinement, TASK-280). `total_seconds` bounds every
/// timestamp.
Transcript build_transcript(const std::vector<int>& tokens, double total_seconds,
                            const BPETokenizer* tokenizer,
                            const analysis::VadResult* vad) {
  Transcript result;
  struct RawSegment {
    double start = 0.0;
    double end = -1.0;  // -1 = not yet bounded
    std::vector<int> token_ids;
  };
  std::vector<RawSegment> raw;
  RawSegment current;
  current.start = 0.0;

  auto clamp = [&](double t) { return std::max(0.0, std::min(t, total_seconds)); };

  for (int id : tokens) {
    if (id == kEndOfText) {
      break;
    }
    if (id == kNoTimestamps) {
      continue;  // model suppressed timestamps: keep a single full-clip segment
    }
    if (is_timestamp_token(id)) {
      // Close the current segment at this boundary and open the next. The
      // next segment starts at the boundary just consumed — reading it from
      // the freshly constructed RawSegment would pick up its `end = -1`
      // unbounded sentinel instead (TASK-271 follow-up, surfaced by the
      // TASK-280 snapping invariants).
      const double boundary = clamp(timestamp_seconds(id));
      current.end = boundary;
      raw.push_back(current);
      current = RawSegment{};
      current.start = boundary;
      continue;
    }
    if (id < kEndOfText) {
      current.token_ids.push_back(id);
    }
    // other special tokens (language/task) cannot appear after the prefix
  }
  current.end = total_seconds;
  raw.push_back(current);

  // Decode each non-empty segment's text and proportion words by characters.
  std::string full;
  std::size_t word_base = 0;  // result.words start index of the current segment
  for (const RawSegment& seg : raw) {
    if (seg.token_ids.empty() || seg.end <= seg.start) {
      continue;
    }
    Segment out;
    out.start = seg.start;
    out.end = seg.end;
    if (tokenizer != nullptr) {
      out.text = trim_ws(tokenizer->decode_tokens(seg.token_ids));
    }
    // Character-proportioned word timing (S-1: shared with sherpa/moonshine).
    // append_proportioned_words early-returns on empty text, matching the old
    // `if (!out.text.empty())` guard, and pushes into both out.words and
    // result.words.
    append_proportioned_words(out, result.words, out.start, out.end);

    if (vad != nullptr) {
      snap_segment_words(out, *vad);
      for (std::size_t i = 0; i < out.words.size(); ++i) {
        result.words[word_base + i] = out.words[i];
      }
    }
    word_base += out.words.size();

    if (!result.segments.empty()) {
      full += ' ';
    }
    full += out.text;
    result.segments.push_back(std::move(out));
  }
  result.text = full;
  return result;
}

}  // namespace asr
}  // namespace oa
