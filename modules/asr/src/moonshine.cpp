// Moonshine ASR path (see moonshine.hpp). Reference semantics mirror the
// upstream moonshine-voice C++ implementation: the encoder eats the raw
// 16 kHz waveform (not mel), the merged decoder drives a token-by-token
// cache-branch loop with named past/present tensors, and text comes from a
// binary tokenizer file. All model files are external bundle assets (MIT).

#include "moonshine.hpp"

#include <oa/analysis/analysis.hpp>
#include <oa/core/log.hpp>
#include <oa/dsp/mono.hpp>
#include <oa/dsp/resample.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace oa {
namespace asr {
namespace {

constexpr std::int64_t kDecoderStartTokenId = 1;  // BOS
constexpr std::int64_t kEosTokenId = 2;
constexpr float kMaxTokensPerSecond = 6.5f;
constexpr int kNumLayers = 6;    // tiny-en
constexpr int kNumKvHeads = 8;
constexpr int kHeadDim = 36;
constexpr int kPastTensorCount = kNumLayers * 2 * 2;  // decoder/encoder × key/value

constexpr std::uint8_t kHeaderMagic[] = {0xFF, 0xFF, 'B', 'T', 'O', 'K'};
constexpr std::size_t kHeaderMagicSize = sizeof(kHeaderMagic);
constexpr std::size_t kHeaderSize = kHeaderMagicSize + 1 + 1 + 4 + 4;  // +ver+enc+count+unk
constexpr std::uint8_t kHeaderVersion = 1;

std::uint32_t read_u32_le(const std::uint8_t* p) {
  return static_cast<std::uint32_t>(static_cast<std::uint32_t>(p[0])) |
         (static_cast<std::uint32_t>(p[1]) << 8) | (static_cast<std::uint32_t>(p[2]) << 16) |
         (static_cast<std::uint32_t>(p[3]) << 24);
}

std::string trim_ws(const std::string& s) {
  const auto is_ws = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
  std::size_t b = 0, e = s.size();
  while (b < e && is_ws(s[b])) ++b;
  while (e > b && is_ws(s[e - 1])) --e;
  return s.substr(b, e - b);
}

// Mono float samples at 16 kHz (the frontend the moonshine encoder expects:
// raw waveform, no mel).
std::vector<float> prepare_waveform(const AudioBuffer& audio) {
  AudioBuffer prepared;
  if (audio.sample_rate() != 16000) {
    auto rs = dsp::resample(audio, 16000);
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

// Character-proportional word timing inside [start, end] (route B's spreading
// half — energy-valley snapping is TASK-280). Appends into the segment and the
// flattened word list.
void append_proportioned_words(Segment& seg, std::vector<Word>& all, double start,
                               double end) {
  if (seg.text.empty()) {
    return;
  }
  std::vector<std::string> words;
  std::size_t i = 0;
  while (i < seg.text.size()) {
    while (i < seg.text.size() && seg.text[i] == ' ') ++i;
    std::size_t b = i;
    while (i < seg.text.size() && seg.text[i] != ' ') ++i;
    if (i > b) {
      words.push_back(seg.text.substr(b, i - b));
    }
  }
  if (words.empty()) {
    return;
  }
  std::size_t total_chars = 0;
  for (const std::string& w : words) {
    total_chars += w.size();
  }
  const double span = end - start;
  double acc = 0.0;
  for (std::size_t w = 0; w < words.size(); ++w) {
    Word out_w;
    out_w.text = words[w];
    out_w.start =
        start + span * (static_cast<double>(acc) / static_cast<double>(total_chars));
    acc += words[w].size();
    out_w.end = (w + 1 == words.size())
                    ? end
                    : start + span * (static_cast<double>(acc) /
                                      static_cast<double>(total_chars));
    seg.words.push_back(out_w);
    all.push_back(out_w);
  }
}

}  // namespace

Status MoonshineTokenizer::load(const std::string& path) {
  std::ifstream ifs(path, std::ios::binary);
  if (!ifs) {
    return Status::error(StatusCode::IoError, "moonshine: cannot open " + path);
  }
  std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(ifs)),
                                 std::istreambuf_iterator<char>());
  if (data.size() < 2) {
    return Status::error(StatusCode::IoError, "moonshine: tokenizer too small: " + path);
  }
  const bool has_header =
      data.size() >= kHeaderSize && std::memcmp(data.data(), kHeaderMagic, kHeaderMagicSize) == 0;
  std::size_t offset = 0;
  std::size_t count = 0;
  if (has_header) {
    offset = kHeaderMagicSize;
    const std::uint8_t version = data[offset++];
    if (version != kHeaderVersion) {
      return Status::error(StatusCode::IoError,
                           "moonshine: unsupported tokenizer version " +
                               std::to_string(version) + " in " + path);
    }
    offset++;  // encoding byte: encode-side only, decode ignores it
    count = read_u32_le(data.data() + offset);
    offset += 4;
    offset += 4;  // unk id (unused on the decode path)
    if (count == 0) {
      return Status::error(StatusCode::IoError, "moonshine: empty tokenizer: " + path);
    }
  }
  tokens_.clear();
  while (offset < data.size() &&
         (count == 0 || tokens_.size() < count)) {
    const std::uint8_t first = data[offset++];
    if (first == 0) {
      tokens_.emplace_back();
      continue;
    }
    std::size_t byte_count = 0;
    if (first < 128) {
      byte_count = first;
    } else {
      if (offset >= data.size()) {
        return Status::error(StatusCode::IoError,
                             "moonshine: truncated tokenizer length byte: " + path);
      }
      byte_count = static_cast<std::size_t>(data[offset]) * 128 + first - 128;
      offset++;
    }
    if (byte_count > data.size() - offset) {
      return Status::error(StatusCode::IoError,
                           "moonshine: truncated tokenizer entry: " + path);
    }
    tokens_.emplace_back(data.begin() + static_cast<std::ptrdiff_t>(offset),
                         data.begin() + static_cast<std::ptrdiff_t>(offset + byte_count));
    offset += byte_count;
  }
  if (tokens_.empty()) {
    return Status::error(StatusCode::IoError, "moonshine: tokenizer has no tokens: " + path);
  }
  return Status::OK();
}

std::string MoonshineTokenizer::decode(const std::vector<std::int64_t>& ids) const {
  std::string out;
  for (std::int64_t id : ids) {
    if (id < 0 || static_cast<std::size_t>(id) >= tokens_.size()) {
      continue;
    }
    const auto& bytes = tokens_[static_cast<std::size_t>(id)];
    out.insert(out.end(), bytes.begin(), bytes.end());
  }
  // The BPE space marker "▁" (U+2581, 0xE2 0x96 0x81) becomes a plain space.
  std::string clean;
  for (std::size_t i = 0; i < out.size(); ++i) {
    if (i + 2 < out.size() && static_cast<std::uint8_t>(out[i]) == 0xE2 &&
        static_cast<std::uint8_t>(out[i + 1]) == 0x96 &&
        static_cast<std::uint8_t>(out[i + 2]) == 0x81) {
      clean += ' ';
      i += 2;
    } else {
      clean += out[i];
    }
  }
  return clean;
}

Transcript moonshine_make_transcript(const std::string& text, double total_seconds) {
  Transcript result;
  Segment seg;
  seg.start = 0.0;
  seg.end = total_seconds;
  seg.text = trim_ws(text);
  append_proportioned_words(seg, result.words, seg.start, seg.end);
  result.text = seg.text;
  result.segments.push_back(std::move(seg));
  return result;
}

StatusOr<Transcript> moonshine_transcribe(dnn::Session& encoder, dnn::Session& decoder,
                                          const MoonshineTokenizer& tokenizer,
                                          const AudioBuffer& audio,
                                          const std::string& vad_model_path) {
  const std::vector<float> wave = prepare_waveform(audio);
  if (wave.empty()) {
    return Status::error(StatusCode::InvalidArg, "moonshine: empty or unresamplable audio");
  }
  const double total_seconds =
      static_cast<double>(audio.num_frames()) / static_cast<double>(audio.sample_rate());

  // The official pipeline runs a silero VAD first and transcribes each
  // speech segment separately — the quantized tiny model degenerates to
  // single-token + EOS on an untrimmed clip. Segmentation here uses the same
  // family: our silero v5 bundle (MIT) through oa::analysis::vadNeural, with
  // the transcriber defaults (threshold 0.5, 0.5 s speech runs, 0.5 s merge).
  analysis::NeuralVadOptions vad_opt;
  vad_opt.model_path = vad_model_path;
  vad_opt.sample_rate = 16000;
  vad_opt.chunk_samples = 512;
  vad_opt.speech_threshold = 0.5f;
  vad_opt.min_speech_chunks = 1;  // segments ride the smoothed mask
  vad_opt.pad_chunks = 16;        // ~0.5 s look-behind, like the official VAD
  auto vad_result = analysis::vadNeural(audio, vad_opt);
  if (!vad_result.ok()) {
    return vad_result.status();
  }

  std::vector<std::pair<int, int>> spans;  // [begin, end) samples @16 kHz
  for (const analysis::TimeSegment& seg : vad_result->segments) {
    int begin = static_cast<int>(seg.start_sec * 16000.0);
    int end = static_cast<int>(seg.end_sec * 16000.0);
    begin = std::max(0, std::min(begin, static_cast<int>(wave.size())));
    end = std::max(begin, std::min(end, static_cast<int>(wave.size())));
    if (end - begin > 0) {
      spans.emplace_back(begin, end);
    }
  }
  if (spans.empty()) {
    spans.emplace_back(0, static_cast<int>(wave.size()));
  }
  // Enforce strict non-overlap so per-segment word times stay monotonic.
  for (std::size_t i = 1; i < spans.size(); ++i) {
    if (spans[i].first < spans[i - 1].second) {
      spans[i].first = spans[i - 1].second;
    }
  }

  Transcript result;
  std::string joined;
  for (const auto& [begin, end] : spans) {
    const std::int64_t len = static_cast<std::int64_t>(end - begin);

    dnn::Tensor values;
    values.type = dnn::DataType::Float32;
    values.shape = {1, len};
    values.data.assign(wave.begin() + begin, wave.begin() + end);

    dnn::Tensor enc_mask;
    enc_mask.type = dnn::DataType::Int64;
    enc_mask.shape = {1, len};
    enc_mask.i64_data.assign(static_cast<std::size_t>(len), 1);

    // Newer exports declare an attention mask, older ones do not. Decide the
    // run shape from the session's declared input count (inputInfo) rather than
    // matching an error string, so a reworded backend diagnostic cannot silently
    // break the fallback. When the backend cannot report input info (e.g. a
    // minimal test backend), fall back to the two-input attempt + count-mismatch
    // retry so behaviour is unchanged there.
    auto enc_inputs = encoder.inputInfo();
    auto enc_out = (enc_inputs.ok() && enc_inputs->size() == 1)
                       ? encoder.run({values})
                       : encoder.run({values, enc_mask});
    if (!enc_out.ok() && enc_inputs.ok() && enc_inputs->size() == 2) {
      enc_out = encoder.run({values});  // mask declared but rejected: try bare
    }
    if (!enc_out.ok() && !enc_inputs.ok() &&
        enc_out.status().message().find("input count mismatch") != std::string::npos) {
      enc_out = encoder.run({values});
    }
    if (!enc_out.ok()) {
      return Status::error(StatusCode::BackendError,
                           "moonshine: encoder run failed: " + enc_out.status().message());
    }
    if (enc_out->empty() || enc_out->at(0).data.empty()) {
      return Status::error(StatusCode::BackendError,
                           "moonshine: encoder returned no hidden states");
    }
    const dnn::Tensor& hidden = enc_out->at(0);

    const double seg_seconds = static_cast<double>(len) / 16000.0;
    const int max_len =
        std::max(1, static_cast<int>(std::ceil(seg_seconds * static_cast<double>(kMaxTokensPerSecond))));

    // Decoder input names (graph-declared; count is 1 + 1 + 1 + 1 + 24):
    // input_ids, encoder_hidden_states, encoder_attention_mask, use_cache_branch,
    // past_key_values.{layer}.{decoder,encoder}.{key,value}.
    std::vector<std::string> past_names;
    past_names.reserve(static_cast<std::size_t>(kPastTensorCount));
    for (int layer = 0; layer < kNumLayers; ++layer) {
      for (const char* side : {"decoder", "encoder"}) {
        for (const char* kv : {"key", "value"}) {
          past_names.push_back("past_key_values." + std::to_string(layer) + "." + side + "." +
                               kv);
        }
      }
    }
    dnn::Tensor zeros;
    zeros.type = dnn::DataType::Float32;
    zeros.shape = {1, kNumKvHeads, 1, kHeadDim};
    zeros.data.assign(static_cast<std::size_t>(kNumKvHeads) * kHeadDim, 0.0f);
    std::vector<dnn::Tensor> past(static_cast<std::size_t>(kPastTensorCount), zeros);

    std::vector<std::int64_t> generated;
    std::vector<std::int64_t> input_ids = {kDecoderStartTokenId};

    for (int step = 0; step < max_len; ++step) {
      std::vector<dnn::Tensor> inputs;
      std::vector<std::string> names;
      inputs.reserve(4 + past.size());
      names.reserve(4 + past.size());

      dnn::Tensor ids;
      ids.type = dnn::DataType::Int64;
      ids.shape = {1, static_cast<std::int64_t>(input_ids.size())};
      ids.i64_data = input_ids;
      inputs.push_back(std::move(ids));
      names.push_back("input_ids");

      inputs.push_back(hidden);
      names.push_back("encoder_hidden_states");

      inputs.push_back(enc_mask);
      names.push_back("encoder_attention_mask");

      dnn::Tensor cache_flag;
      cache_flag.type = dnn::DataType::Bool;
      cache_flag.shape = {1};
      cache_flag.b_data = {step > 0 ? std::uint8_t{1} : std::uint8_t{0}};
      inputs.push_back(std::move(cache_flag));
      names.push_back("use_cache_branch");

      for (std::size_t i = 0; i < past.size(); ++i) {
        inputs.push_back(past[i]);
        names.push_back(past_names[i]);
      }

      auto out = decoder.run(inputs, names, {});
      if (!out.ok()) {
        return Status::error(StatusCode::BackendError,
                             "moonshine: decoder run failed: " + out.status().message());
      }
      auto& outs = out.value();
      if (outs.size() < 1 + past.size() || outs[0].data.empty() ||
          outs[0].shape.size() < 2) {
        return Status::error(StatusCode::BackendError,
                             "moonshine: decoder returned too few outputs");
      }

      // Argmax over the last position of logits [batch, seq, vocab].
      const std::size_t vocab = static_cast<std::size_t>(outs[0].shape.back());
      if (vocab == 0 || outs[0].data.size() % vocab != 0) {
        return Status::error(StatusCode::BackendError, "moonshine: bad logits shape");
      }
      const std::size_t rows = outs[0].data.size() / vocab;
      const float* last = outs[0].data.data() + (rows - 1) * vocab;
      std::int64_t next = -1;
      float best = -std::numeric_limits<float>::max();
      for (std::size_t i = 0; i < vocab; ++i) {
        if (last[i] > best) {
          best = last[i];
          next = static_cast<std::int64_t>(i);
        }
      }
      if (next == kEosTokenId) {
        break;
      }
      generated.push_back(next);
      input_ids = {next};

      // Decoder-side present.* tensors carry state across every step; the
      // encoder cross-attention K/V are emitted in full only on step 0
      // (use_cache_branch=false) — [1,8,T,36] — and come back empty on the
      // cached steps. They must be harvested exactly once at step 0: feeding
      // zero encoder K/V makes every later step attend to nothing and the
      // logits collapse to EOS after one token (SPIKE-281, gdb-verified
      // against the moonshine-voice reference loop).
      for (int layer = 0; layer < kNumLayers; ++layer) {
        const std::size_t base = 1 + static_cast<std::size_t>(layer) * 4;
        if (outs.size() < base + 4) {
          return Status::error(StatusCode::BackendError,
                               "moonshine: decoder returned too few outputs");
        }
        past[static_cast<std::size_t>(layer) * 4 + 0] = outs[base + 0];  // .decoder.key
        past[static_cast<std::size_t>(layer) * 4 + 1] = outs[base + 1];  // .decoder.value
        if (step == 0) {  // harvest encoder cross-attn K/V once (v0.1.6 rule)
          past[static_cast<std::size_t>(layer) * 4 + 2] = outs[base + 2];  // .encoder.key
          past[static_cast<std::size_t>(layer) * 4 + 3] = outs[base + 3];  // .encoder.value
        }
      }
    }

    // Per-segment text mapped back onto the original timeline.
    const std::string seg_text = trim_ws(tokenizer.decode(generated));

    if (seg_text.empty()) {
      continue;
    }
    const double seg_start = static_cast<double>(begin) / 16000.0;
    const double seg_end = static_cast<double>(end) / 16000.0;
    Segment out_seg;
    out_seg.start = seg_start;
    out_seg.end = seg_end;
    out_seg.text = seg_text;
    append_proportioned_words(out_seg, result.words, seg_start, seg_end);
    if (!result.segments.empty()) {
      joined += ' ';
    }
    joined += seg_text;
    result.segments.push_back(std::move(out_seg));
  }

  if (result.segments.empty()) {
    // No speech anywhere in the clip: honest empty transcript, still a
    // single full-clip segment so callers see the coverage.
    result = moonshine_make_transcript("", total_seconds);
  }
  result.text = joined;
return result;
}

}  // namespace asr
}  // namespace oa
