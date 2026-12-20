// Piper voice synthesis (phoneme-id layer) for oa::tts (TASK-276). A voice
// bundle is a piper VITS ONNX plus its .json config, wrapped in the OpenAudio
// MANIFEST layout (architecture = piper-vits-1; model/voice_config keys).
// The inference contract matches piper 1.5: input [1,N] int64 phoneme ids,
// input_lengths [1] int64, scales [3] float (noise_scale, length_scale,
// noise_w — order verified against the real voice: length_scale is the one
// that stretches), output [1,1,1,M] float at the voice's sample rate.
// The text → phoneme front end is decision D1 (TASK-278) and stays an
// explicit error here.

#include <oa/tts/tts.hpp>
#include <oa/dnn/bundle.hpp>
#include <oa/dnn/dnn.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <string>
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
    if (auto st = parseValue(&v); !st.ok()) {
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

  Status parseValue(JsonValue* out) {
    skip_ws();
    if (pos_ >= text_.size()) {
      return Status::error(StatusCode::InvalidArg, "tts: unexpected end of voice config");
    }
    const char c = text_[pos_];
    if (c == '{') return parseObject(out);
    if (c == '[') return parseArray(out);
    if (c == '"') {
      out->type = JsonValue::Type::String;
      return parseString(&out->string_value);
    }
    if (c == 't' || c == 'f') return parseBool(out);
    if (c == 'n') return parseNull(out);
    return parseNumber(out);
  }

  Status parseObject(JsonValue* out) {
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
      if (auto st = parseValue(&value); !st.ok()) {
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

  Status parseArray(JsonValue* out) {
    out->type = JsonValue::Type::Array;
    ++pos_;  // [
    skip_ws();
    if (consume(']')) {
      return Status::OK();
    }
    while (true) {
      JsonValue value;
      if (auto st = parseValue(&value); !st.ok()) {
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
            // \uXXXX: keep the 4 hex digits as UTF-8 (BMP only — enough for
            // phoneme symbols; surrogates are not a voice-config concern).
            if (pos_ + 4 > text_.size()) {
              return Status::error(StatusCode::InvalidArg, "tts: truncated \\u escape");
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
    while (pos_ < text_.size() &&
           (std::isdigit(static_cast<unsigned char>(text_[pos_])) || text_[pos_] == '-' ||
            text_[pos_] == '+' || text_[pos_] == '.' || text_[pos_] == 'e' ||
            text_[pos_] == 'E')) {
      ++pos_;
    }
    if (pos_ == start) {
      return Status::error(StatusCode::InvalidArg, "tts: expected number in voice config");
    }
    out->number_value = std::strtod(text_.c_str() + start, nullptr);
    return Status::OK();
  }

  const std::string& text_;
  std::size_t pos_ = 0;
};

// ─────────────────────────────────────────────────────────────────────────────
// Voice config (piper .json)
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

}  // namespace

StatusOr<AudioBuffer> synthesizePhonemeIds(const std::vector<std::int64_t>& phoneme_ids,
                                           const VoiceOptions& options) {
  if (options.model_path.empty()) {
    return Status::error(StatusCode::InvalidArg, "tts: model_path is empty");
  }

  // MANIFEST admission (fail-closed like every model bundle) + the piper
  // layout keys this path needs.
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
  const std::string model_file = manifest.value().get("model");
  const std::string config_file = manifest.value().get("voice_config");
  if (model_file.empty() || config_file.empty()) {
    return Status::error(StatusCode::InvalidArg,
                         "tts: MANIFEST must declare model and voice_config: " +
                             options.model_path);
  }

  const std::string config_text = read_file_or_empty(options.model_path + "/" + config_file);
  if (config_text.empty()) {
    return Status::error(StatusCode::BackendError,
                         "tts: cannot read voice config: " + config_file);
  }
  auto cfg = parse_voice_config(config_text);
  if (!cfg.ok()) {
    return cfg.status();
  }

  if (phoneme_ids.empty()) {
    return Status::error(StatusCode::InvalidArg, "tts: empty phoneme id sequence");
  }
  for (std::int64_t id : phoneme_ids) {
    if (id < 0 || id >= cfg.value().num_symbols) {
      return Status::error(StatusCode::InvalidArg,
                           "tts: phoneme id out of range [0, " +
                               std::to_string(cfg.value().num_symbols) + "): " +
                               std::to_string(id));
    }
  }

  auto backend = dnn::createBackend(options.backend.empty() ? "onnxruntime" : options.backend);
  if (!backend) {
    return Status::error(StatusCode::BackendError, "tts: failed to create inference backend");
  }
  dnn::Session session(std::move(backend));
  if (auto st = session.load(options.model_path + "/" + model_file); !st.ok()) {
    return Status::error(StatusCode::BackendError,
                         "tts: failed to load voice model: " + model_file);
  }

  // Bare phonemes wrapped in the voice's BOS/EOS (the piper pipeline adds
  // them around every utterance; no padding is needed in this export).
  std::vector<std::int64_t> full_ids;
  full_ids.reserve(phoneme_ids.size() + 2);
  full_ids.push_back(cfg.value().bos_id);
  full_ids.insert(full_ids.end(), phoneme_ids.begin(), phoneme_ids.end());
  full_ids.push_back(cfg.value().eos_id);

  dnn::Tensor input;
  input.type = dnn::DataType::Int64;
  input.shape = {1, static_cast<std::int64_t>(full_ids.size())};
  input.i64_data = full_ids;

  dnn::Tensor lengths;
  lengths.type = dnn::DataType::Int64;
  lengths.shape = {1};
  lengths.i64_data = {static_cast<std::int64_t>(full_ids.size())};

  const float length_scale =
      options.length_scale > 0.0f ? options.length_scale : cfg.value().length_scale;
  dnn::Tensor scales;
  scales.type = dnn::DataType::Float32;
  scales.shape = {3};
  scales.data = {cfg.value().noise_scale, length_scale, cfg.value().noise_w};

  std::vector<dnn::Tensor> inputs{std::move(input), std::move(lengths), std::move(scales)};

  // Multi-speaker exports carry a sid input; single-speaker ones do not.
  auto graph_inputs = session.inputInfo();
  if (graph_inputs.ok()) {
    for (const auto& meta : graph_inputs.value()) {
      if (meta.name == "sid") {
        dnn::Tensor sid;
        sid.type = dnn::DataType::Int64;
        sid.shape = {1};
        sid.i64_data = {cfg.value().default_speaker_id};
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

  AudioBuffer result(audio.size(), AudioFormat{cfg.value().sample_rate, 1});
  for (std::size_t i = 0; i < audio.size(); ++i) {
    // The VITS output is roughly in [-1, 1]; clamp rather than assume.
    result.data()[i] = std::clamp(audio[i], -1.0f, 1.0f);
  }
  return result;
}

StatusOr<AudioBuffer> synthesize(std::string_view /*text*/, const VoiceOptions& /*options*/) {
  // Honest gap, not a stub: the text → phoneme front end is decision D1 and
  // lands with TASK-278 (SPIKE-277 recommendation pending owner sign-off).
  return Status::error(StatusCode::NotImplemented,
                       "tts: G2P front end not wired (decision D1, TASK-278) — "
                       "use synthesizePhonemeIds() until then");
}

}  // namespace tts
}  // namespace oa
