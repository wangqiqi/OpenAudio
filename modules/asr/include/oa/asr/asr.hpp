#pragma once

#include <oa/core/core.hpp>

#include <memory>
#include <string>
#include <vector>

namespace oa {
namespace asr {

struct Options {
  std::string model_path;
  std::string language;
  /// Opt-in decoder KV-cache: also load `decoder_with_past_model.onnx` and decode
  /// one token at a time with cached self/cross-attention key/values. This makes
  /// repeated `transcribe()` calls on one `Recognizer` faster (the extra decoder
  /// load is amortized across calls); it is a no-op for a single call, so the
  /// default `false` keeps the one-shot path's behaviour and latency unchanged.
  bool kv_cache = false;
};

/// A word with its time span (seconds from clip start). Bounds come from
/// whisper timestamp tokens distributed across the segment's words by
/// character proportion (energy-valley snapping is a planned refinement).
struct Word {
  std::string text;
  double start = 0.0;
  double end = 0.0;
};

/// A timestamped span between two whisper timestamp tokens (or the clip
/// bounds when the model suppresses timestamps).
struct Segment {
  std::string text;
  double start = 0.0;
  double end = 0.0;
  std::vector<Word> words;
};

struct Transcript {
  std::string text;
  std::vector<Segment> segments;
  /// All words across segments, in order (mirror of segments[].words).
  std::vector<Word> words;
};

StatusOr<Transcript> transcribe(const AudioBuffer& audio, const Options& options = {});

/// A reusable recognizer: loads the whisper bundle (encoder + decoder sessions
/// and the BPE tokenizer) once via `create()`, then `transcribe()` reuses the
/// loaded model for every clip. This amortizes the one-time model load (~400 ms)
/// across many calls, so transcribing a batch of clips with one recognizer is
/// far cheaper than calling the one-shot `transcribe()` per clip.
///
/// The caller owns the lifetime: keep the recognizer alive across calls and
/// invoke `transcribe()` sequentially — it is not thread-safe. The recognizer is
/// move-only (it owns inference sessions); build it with `create()`.
class Recognizer {
 public:
  /// Default-constructs an empty recognizer with no model loaded. Prefer
  /// `create()`; `transcribe()` on an empty recognizer returns an error.
  /// Defined out-of-line in asr.cpp so `Impl` stays incomplete here (pimpl).
  Recognizer();

  /// Load the model bundle rooted at `options.model_path` and remember
  /// `options.language` for every transcription. Returns an error when the model
  /// files are missing or cannot be loaded. A missing/unreadable tokenizer is
  /// non-fatal: transcription still runs and falls back to a token-count string.
  static StatusOr<Recognizer> create(const Options& options = {});

  /// Transcribe one clip with the already-loaded model, using the language set
  /// at `create()` time.
  StatusOr<Transcript> transcribe(const AudioBuffer& audio);

  Recognizer(Recognizer&&) noexcept;
  Recognizer& operator=(Recognizer&&) noexcept;
  ~Recognizer();

  Recognizer(const Recognizer&) = delete;
  Recognizer& operator=(const Recognizer&) = delete;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace asr
}  // namespace oa
