#pragma once

#include <oa/core/core.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace oa {
namespace tts {

/// Voice bundle location and synthesis knobs. The bundle is a piper voice
/// package in the OpenAudio MANIFEST layout (architecture = piper-vits-1:
/// `model` = VITS ONNX, `voice_config` = the voice .json with the phoneme
/// id map, sample rate and inference scales).
struct VoiceOptions {
  std::string model_path;
  /// dnn backend name (dnn::createBackend registry). Exposed for tests and
  /// hosts that register extra backends; most callers never touch it.
  std::string backend = "onnxruntime";
  /// Speaking-rate factor over the voice's configured length scale.
  /// 0 (default) uses the value from the voice config unchanged.
  float length_scale = 0.0f;
};

/// Synthesize one utterance from a raw phoneme-id sequence (the phoneme-id
/// layer of the piper pipeline). The ids are bare phonemes; the voice's
/// BOS/EOS are wrapped around them here. Returns mono float PCM at the
/// voice's sample rate (typically 22.05 kHz), values in [-1, 1].
///
/// The text → phoneme front end runs through the bundle's lexicon plus the
/// in-tree G2P-lite (decision D1, TASK-278); `synthesize()` below is the
/// text-side answer.
StatusOr<AudioBuffer> synthesizePhonemeIds(const std::vector<std::int64_t>& phoneme_ids,
                                           const VoiceOptions& options);

/// Text entry point. Runs text → phoneme ids (bundle lexicon + in-tree
/// G2P-lite) → audio. Out-of-vocabulary text is an explicit error Status —
/// never a silent placeholder or a best-effort guess.
StatusOr<AudioBuffer> synthesize(std::string_view text, const VoiceOptions& options = {});

}  // namespace tts
}  // namespace oa
