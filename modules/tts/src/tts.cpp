// Piper voice synthesis for oa::tts (TASK-276/278). A voice bundle is a
// piper VITS ONNX plus its .json config, wrapped in the OpenAudio MANIFEST
// layout (architecture = piper-vits-1; model/voice_config keys, and
// `lexicon` for the text-entry G2P route). The inference contract matches
// piper 1.5: input [1,N] int64 phoneme ids, input_lengths [1] int64,
// scales [3] float (noise_scale, length_scale, noise_w — order verified
// against the real voice: length_scale is the one that stretches), output
// [1,1,1,M] float at the voice's sample rate.
//
// Text entry (TASK-278, decision D1 route (d)+(a)): the bundle's lexicon
// plus the in-tree G2P-lite (g2p.cpp) turn text into phoneme ids; unknown
// text is an explicit error, never a silent guess.

#include <oa/tts/tts.hpp>
#include <oa/dnn/bundle.hpp>
#include <oa/dnn/dnn.hpp>

#include "g2p.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace oa {
namespace tts {
namespace {

// ─────────────────────────────────────────────────────────────────────────────
// Minimal JSON reader for the voice config: objects, arrays, strings,
// numbers, booleans/null. The piper voice .json is small and its schema is
// known, so a flat DOM is enough — no third-party parser (hard rule 3).
// ─────────────────────────────────────────────────────────────────────────────

struct JsonValue {
  enum class Type { Null, Bool, Number, String, Array, Object };
  Type type = Type::Null;
  bool bool_value = false;
  double number_value = 0.0;
  std::string string_value;
  std::vector<JsonValue> array;
  std::map<std::string, JsonValue> object;
};

class JsonParser {
 public:
  explicit JsonParser(const std::string& text) : text_(text) {}

  StatusOr<JsonValue> parse() {
    skip_ws();
    JsonValue v;
    if (auto st = parseValue(&v, 0); !st.ok()) {
      return st;
    }
    skip_ws();
    if (pos_ != text_.size()) {
      return Status::error(StatusCode::InvalidArg,
                           "tts: trailing content in voice config at offset " +
                               std::to_string(pos_));
    }
    return v;
  }

 private:
  // FB-6: cap recursion depth the same way the annotation JSON parser does
  // (formats/json.cpp kMaxDepth) — voice_config is an untrusted bundle file and
  // parseValue <-> parseObject/parseArray mutually recurse without a bound.
  static constexpr int kMaxDepth = 256;

  void skip_ws() {
    while (pos_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[pos_]))) {
      ++pos_;
    }
  }

  bool consume(char c) {
    if (pos_ < text_.size() && text_[pos_] == c) {
      ++pos_;
      return true;
    }
    return false;
  }

  Status parseValue(JsonValue* out, int depth) {
    if (depth > kMaxDepth) {
      return Status::error(StatusCode::InvalidArg,
                           "tts: maximum nesting depth exceeded in voice config");
    }
    skip_ws();
    if (pos_ >= text_.size()) {
      return Status::error(StatusCode::InvalidArg, "tts: unexpected end of voice config");
    }
    const char c = text_[pos_];
    if (c == '{') return parseObject(out, depth);
    if (c == '[') return parseArray(out, depth);
    if (c == '"') {
      out->type = JsonValue::Type::String;
      return parseString(&out->string_value);
    }
    if (c == 't' || c == 'f') return parseBool(out);
    if (c == 'n') return parseNull(out);
    return parseNumber(out);
  }

  Status parseObject(JsonValue* out, int depth) {
    out->type = JsonValue::Type::Object;
    ++pos_;  // {
    skip_ws();
    if (consume('}')) {
      return Status::OK();
    }
    while (true) {
      skip_ws();
      if (pos_ >= text_.size() || text_[pos_] != '"') {
        return Status::error(StatusCode::InvalidArg,
                             "tts: expected object key in voice config");
      }
      std::string key;
      if (auto st = parseString(&key); !st.ok()) {
        return st;
      }
      skip_ws();
      if (!consume(':')) {
        return Status::error(StatusCode::InvalidArg, "tts: expected ':' in voice config");
      }
      JsonValue value;
      if (auto st = parseValue(&value, depth + 1); !st.ok()) {
        return st;
      }
      out->object[std::move(key)] = std::move(value);
      skip_ws();
      if (consume(',')) {
        continue;
      }
      if (consume('}')) {
        return Status::OK();
      }
      return Status::error(StatusCode::InvalidArg, "tts: expected ',' or '}' in voice config");
    }
  }

  Status parseArray(JsonValue* out, int depth) {
    out->type = JsonValue::Type::Array;
    ++pos_;  // [
    skip_ws();
    if (consume(']')) {
      return Status::OK();
    }
    while (true) {
      JsonValue value;
      if (auto st = parseValue(&value, depth + 1); !st.ok()) {
        return st;
      }
      out->array.push_back(std::move(value));
      skip_ws();
      if (consume(',')) {
        continue;
      }
      if (consume(']')) {
        return Status::OK();
      }
      return Status::error(StatusCode::InvalidArg, "tts: expected ',' or ']' in voice config");
    }
  }

  Status parseString(std::string* out) {
    ++pos_;  // opening quote
    while (pos_ < text_.size()) {
      const char c = text_[pos_++];
      if (c == '"') {
        return Status::OK();
      }
      if (c == '\\') {
        if (pos_ >= text_.size()) {
          break;
        }
        const char esc = text_[pos_++];
        switch (esc) {
          case '"': out->push_back('"'); break;
          case '\\': out->push_back('\\'); break;
          case '/': out->push_back('/'); break;
          case 'b': out->push_back('\b'); break;
          case 'f': out->push_back('\f'); break;
          case 'n': out->push_back('\n'); break;
          case 'r': out->push_back('\r'); break;
          case 't': out->push_back('\t'); break;
          case 'u': {
            // \uXXXX: BMP code points as UTF-8 (enough for phoneme symbols).
            if (pos_ + 4 > text_.size()) {
              return Status::error(StatusCode::InvalidArg, "tts: truncated \\u escape");
            }
            // All four characters must be hex digits — otherwise a malformed
            // escape like "\uXY1Z" would silently decode to a prefix value.
            for (int k = 0; k < 4; ++k) {
              if (!std::isxdigit(static_cast<unsigned char>(text_[pos_ + k]))) {
                return Status::error(StatusCode::InvalidArg,
                                     "tts: non-hex digit in \\u escape");
              }
            }
            const unsigned cp = static_cast<unsigned>(std::strtoul(text_.c_str() + pos_, nullptr, 16));
            pos_ += 4;
            if (cp < 0x80) {
              out->push_back(static_cast<char>(cp));
            } else if (cp < 0x800) {
              out->push_back(static_cast<char>(0xC0 | (cp >> 6)));
              out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else {
              out->push_back(static_cast<char>(0xE0 | (cp >> 12)));
              out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
              out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
            break;
          }
          default:
            return Status::error(StatusCode::InvalidArg, "tts: bad escape in voice config");
        }
        continue;
      }
      out->push_back(c);
    }
    return Status::error(StatusCode::InvalidArg, "tts: unterminated string in voice config");
  }

  Status parseBool(JsonValue* out) {
    out->type = JsonValue::Type::Bool;
    if (text_.compare(pos_, 4, "true") == 0) {
      out->bool_value = true;
      pos_ += 4;
    } else if (text_.compare(pos_, 5, "false") == 0) {
      out->bool_value = false;
      pos_ += 5;
    } else {
      return Status::error(StatusCode::InvalidArg, "tts: bad literal in voice config");
    }
    return Status::OK();
  }

  Status parseNull(JsonValue* out) {
    out->type = JsonValue::Type::Null;
    if (text_.compare(pos_, 4, "null") == 0) {
      pos_ += 4;
      return Status::OK();
    }
    return Status::error(StatusCode::InvalidArg, "tts: bad literal in voice config");
  }

  Status parseNumber(JsonValue* out) {
    out->type = JsonValue::Type::Number;
    const std::size_t start = pos_;
    // Consume the candidate token, then require strtod to have consumed the
    // whole thing — otherwise a malformed literal like "1.2.3" or "e5" would
    // be silently truncated to a prefix value (FB S-13).
    while (pos_ < text_.size() &&
           (std::isdigit(static_cast<unsigned char>(text_[pos_])) || text_[pos_] == '-' ||
            text_[pos_] == '+' || text_[pos_] == '.' || text_[pos_] == 'e' ||
            text_[pos_] == 'E')) {
      ++pos_;
    }
    if (pos_ == start) {
      return Status::error(StatusCode::InvalidArg, "tts: expected number in voice config");
    }
    char* end = nullptr;
    const double value = std::strtod(text_.c_str() + start, &end);
    if (static_cast<std::size_t>(end - (text_.c_str() + start)) != pos_ - start) {
      return Status::error(StatusCode::InvalidArg,
                           "tts: malformed number in voice config");
    }
    out->number_value = value;
    return Status::OK();
  }

  const std::string& text_;
  std::size_t pos_ = 0;
};

// ─────────────────────────────────────────────────────────────────────────────
// Voice config (piper .json) + bundle loading
// ─────────────────────────────────────────────────────────────────────────────

struct VoiceConfig {
  int sample_rate = 0;
  float noise_scale = 0.0f;
  float length_scale = 1.0f;
  float noise_w = 0.0f;
  std::int64_t bos_id = -1;  // "^"
  std::int64_t eos_id = -1;  // "$"
  std::int64_t num_symbols = 0;
  std::int64_t default_speaker_id = 0;
  std::map<std::string, std::int64_t> symbol_to_id;  // the phoneme_id_map
};

const JsonValue* findValue(const JsonValue& v, const std::string& key) {
  const auto it = v.object.find(key);
  return it == v.object.end() ? nullptr : &it->second;
}

StatusOr<VoiceConfig> parse_voice_config(const std::string& text) {
  JsonParser parser(text);
  auto root_result = parser.parse();
  if (!root_result.ok()) {
    return root_result.status();
  }
  const JsonValue& root = root_result.value();

  VoiceConfig cfg;
  if (const JsonValue* audio = findValue(root, "audio")) {
    if (const JsonValue* sr = findValue(*audio, "sample_rate")) {
      cfg.sample_rate = static_cast<int>(sr->number_value);
    }
  }
  if (cfg.sample_rate <= 0) {
    return Status::error(StatusCode::InvalidArg, "tts: voice config missing audio.sample_rate");
  }
  if (const JsonValue* inf = findValue(root, "inference")) {
    if (const JsonValue* v = findValue(*inf, "noise_scale")) cfg.noise_scale = static_cast<float>(v->number_value);
    if (const JsonValue* v = findValue(*inf, "length_scale")) cfg.length_scale = static_cast<float>(v->number_value);
    if (const JsonValue* v = findValue(*inf, "noise_w")) cfg.noise_w = static_cast<float>(v->number_value);
  }
  const JsonValue* map = findValue(root, "phoneme_id_map");
  if (map == nullptr || map->type != JsonValue::Type::Object || map->object.empty()) {
    return Status::error(StatusCode::InvalidArg, "tts: voice config missing phoneme_id_map");
  }
  for (const auto& [symbol, ids] : map->object) {
    if (ids.array.empty() || ids.array.front().type != JsonValue::Type::Number) {
      return Status::error(StatusCode::InvalidArg,
                           "tts: phoneme_id_map entry without id for '" + symbol + "'");
    }
    const std::int64_t id = static_cast<std::int64_t>(ids.array.front().number_value);
    cfg.symbol_to_id[symbol] = id;
    if (symbol == "^") cfg.bos_id = id;
    if (symbol == "$") cfg.eos_id = id;
    if (id + 1 > cfg.num_symbols) {
      cfg.num_symbols = id + 1;
    }
  }
  if (cfg.bos_id < 0 || cfg.eos_id < 0) {
    return Status::error(StatusCode::InvalidArg,
                         "tts: voice config phoneme_id_map lacks '^'/'$' BOS/EOS");
  }
  if (const JsonValue* v = findValue(root, "num_symbols")) {
    if (v->number_value > 0) {
      cfg.num_symbols = static_cast<std::int64_t>(v->number_value);
    }
  }
  if (const JsonValue* v = findValue(root, "default_speaker_id")) {
    cfg.default_speaker_id = static_cast<std::int64_t>(v->number_value);
  }
  return cfg;
}

std::string read_file_or_empty(const std::string& path) {
  std::ifstream ifs(path, std::ios::binary);
  if (!ifs) {
    return {};
  }
  return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

/// A validated voice bundle: MANIFEST admitted, config parsed.
struct VoiceBundle {
  std::string model_file;
  std::string config_file;
  std::string lexicon_file;  // empty when the MANIFEST has no lexicon key
  VoiceConfig cfg;
};

StatusOr<VoiceBundle> loadVoiceBundle(const VoiceOptions& options) {
  if (options.model_path.empty()) {
    return Status::error(StatusCode::InvalidArg, "tts: model_path is empty");
  }
  auto manifest = dnn::loadBundleManifest(options.model_path);
  if (!manifest.ok()) {
    return Status::error(StatusCode::InvalidArg,
                         "tts: voice bundles require a MANIFEST: " + options.model_path);
  }
  if (auto v = dnn::validateBundle(manifest.value()); !v.ok()) {
    return Status::error(StatusCode::InvalidArg, "tts: " + v.message());
  }
  if (manifest.value().get("architecture") != "piper-vits-1") {
    return Status::error(StatusCode::InvalidArg,
                         "tts: MANIFEST architecture must be piper-vits-1, got '" +
                             manifest.value().get("architecture") + "'");
  }
  VoiceBundle bundle;
  // Resolve each declared file against the bundle dir through the manifest's
  // path check (FB-5) so a crafted MANIFEST cannot point at files outside the
  // bundle. The fields hold bundle-relative-safe full paths from here on.
  {
    auto model = manifest.value().resolveInBundle(options.model_path, "model");
    if (!model.ok()) {
      return Status::error(StatusCode::InvalidArg, "tts: " + model.status().message());
    }
    bundle.model_file = model.value();
    auto config = manifest.value().resolveInBundle(options.model_path, "voice_config");
    if (!config.ok()) {
      return Status::error(StatusCode::InvalidArg, "tts: " + config.status().message());
    }
    bundle.config_file = config.value();
    // lexicon is optional: an absent key stays empty (no lexicon in the bundle).
    const std::string lexicon_key = manifest.value().get("lexicon");
    if (!lexicon_key.empty()) {
      auto lexicon = manifest.value().resolveInBundle(options.model_path, "lexicon");
      if (!lexicon.ok()) {
        return Status::error(StatusCode::InvalidArg, "tts: " + lexicon.status().message());
      }
      bundle.lexicon_file = lexicon.value();
    }
  }

  const std::string config_text = read_file_or_empty(bundle.config_file);
  if (config_text.empty()) {
    return Status::error(StatusCode::BackendError,
                         "tts: cannot read voice config: " + bundle.config_file);
  }
  auto cfg = parse_voice_config(config_text);
  if (!cfg.ok()) {
    return cfg.status();
  }
  bundle.cfg = std::move(cfg.value());
  return bundle;
}

StatusOr<dnn::Session> openVoiceSession(const VoiceOptions& options,
                                        const VoiceBundle& bundle) {
  auto backend = dnn::createBackend(options.backend.empty() ? "onnxruntime" : options.backend);
  if (!backend) {
    return Status::error(StatusCode::BackendError, "tts: failed to create inference backend");
  }
  dnn::Session session(std::move(backend));
  if (auto st = session.load(bundle.model_file); !st.ok()) {
    return Status::error(StatusCode::BackendError,
                         "tts: failed to load voice model: " + bundle.model_file);
  }
  return session;
}

/// Full synthesis sequence → AudioBuffer (BOS/EOS already wrapped).
StatusOr<AudioBuffer> runVits(dnn::Session& session, const VoiceBundle& bundle,
                              const std::vector<std::int64_t>& full_ids,
                              float length_scale_override) {
  dnn::Tensor input;
  input.type = dnn::DataType::Int64;
  input.shape = {1, static_cast<std::int64_t>(full_ids.size())};
  input.i64_data = full_ids;

  dnn::Tensor lengths;
  lengths.type = dnn::DataType::Int64;
  lengths.shape = {1};
  lengths.i64_data = {static_cast<std::int64_t>(full_ids.size())};

  const float length_scale =
      length_scale_override > 0.0f ? length_scale_override : bundle.cfg.length_scale;
  dnn::Tensor scales;
  scales.type = dnn::DataType::Float32;
  scales.shape = {3};
  scales.data = {bundle.cfg.noise_scale, length_scale, bundle.cfg.noise_w};

  std::vector<dnn::Tensor> inputs{std::move(input), std::move(lengths), std::move(scales)};

  // Multi-speaker exports carry a sid input; single-speaker ones do not.
  auto graph_inputs = session.inputInfo();
  if (graph_inputs.ok()) {
    for (const auto& meta : graph_inputs.value()) {
      if (meta.name == "sid") {
        dnn::Tensor sid;
        sid.type = dnn::DataType::Int64;
        sid.shape = {1};
        sid.i64_data = {bundle.cfg.default_speaker_id};
        inputs.push_back(std::move(sid));
        break;
      }
    }
  }

  auto out = session.run(inputs);
  if (!out.ok()) {
    return Status::error(StatusCode::BackendError, "tts: voice model run failed: " + out.status().message());
  }
  if (out->empty() || out->at(0).data.empty()) {
    return Status::error(StatusCode::BackendError, "tts: voice model returned no audio");
  }
  const std::vector<float>& audio = out->at(0).data;

  AudioBuffer result(audio.size(), AudioFormat{bundle.cfg.sample_rate, 1});
  for (std::size_t i = 0; i < audio.size(); ++i) {
    // The VITS output is roughly in [-1, 1]; clamp rather than assume.
    result.data()[i] = std::clamp(audio[i], -1.0f, 1.0f);
  }
  return result;
}

}  // namespace

StatusOr<AudioBuffer> synthesizePhonemeIds(const std::vector<std::int64_t>& phoneme_ids,
                                           const VoiceOptions& options) {
  auto bundle = loadVoiceBundle(options);
  if (!bundle.ok()) {
    return bundle.status();
  }

  if (phoneme_ids.empty()) {
    return Status::error(StatusCode::InvalidArg, "tts: empty phoneme id sequence");
  }
  for (std::int64_t id : phoneme_ids) {
    if (id < 0 || id >= bundle.value().cfg.num_symbols) {
      return Status::error(StatusCode::InvalidArg,
                           "tts: phoneme id out of range [0, " +
                               std::to_string(bundle.value().cfg.num_symbols) + "): " +
                               std::to_string(id));
    }
  }

  auto session = openVoiceSession(options, bundle.value());
  if (!session.ok()) {
    return session.status();
  }

  // Bare phonemes wrapped in the voice's BOS/EOS (the piper pipeline adds
  // them around every utterance; no padding is needed in this export).
  std::vector<std::int64_t> full_ids;
  full_ids.reserve(phoneme_ids.size() + 2);
  full_ids.push_back(bundle.value().cfg.bos_id);
  full_ids.insert(full_ids.end(), phoneme_ids.begin(), phoneme_ids.end());
  full_ids.push_back(bundle.value().cfg.eos_id);

  return runVits(session.value(), bundle.value(), full_ids, options.length_scale);
}

StatusOr<AudioBuffer> synthesize(std::string_view text, const VoiceOptions& options) {
  // Text → ids rides the bundle lexicon + G2P-lite (decision D1 route
  // (d)+(a)); without a lexicon segment the text entry stays an explicit
  // error rather than a guess.
  auto bundle = loadVoiceBundle(options);
  if (!bundle.ok()) {
    return bundle.status();
  }
  if (bundle.value().lexicon_file.empty()) {
    return Status::error(StatusCode::InvalidArg,
                         "tts: voice bundle has no lexicon segment — synthesize(text) "
                         "needs a MANIFEST 'lexicon' key (D1 pre-phonemized route)");
  }

  auto session = openVoiceSession(options, bundle.value());
  if (!session.ok()) {
    return session.status();
  }

  Lexicon lexicon;
  if (auto st = loadLexicon(bundle.value().lexicon_file,
                            bundle.value().cfg.symbol_to_id, &lexicon);
      !st.ok()) {
    return st;
  }
  auto ids = textToPhonemeIds(std::string(text), lexicon,
                              bundle.value().cfg.symbol_to_id,
                              bundle.value().cfg.bos_id, bundle.value().cfg.eos_id);
  if (!ids.ok()) {
    return ids.status();
  }
  return runVits(session.value(), bundle.value(), ids.value(), options.length_scale);
}

}  // namespace tts
}  // namespace oa
