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
  /// Inference backend name (dnn::createBackend registry; "onnxruntime" by
  /// default). Exposed for tests and hosts that register extra backends via
  /// dnn::registerBackend; most callers never touch it.
  std::string backend = "onnxruntime";
  /// Opt-in escape hatch for legacy whisper bundles that predate the MANIFEST
  /// license-admission scheme (e.g. whisper-tiny-timestamped). When `false`
  /// (the default) a bundle directory without a MANIFEST is rejected, matching
  /// the fail-closed admission of `analysis`/`tts`/`StreamingRecognizer`. Set
  /// `true` only for trusted pre-MANIFEST bundles; the degradation is logged.
  bool allow_legacy = false;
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

/// Incremental (streaming) recognizer for sherpa-onnx streaming transducer
/// bundles (MANIFEST `architecture = sherpa-zipformer-streaming`): feed
/// arbitrary-size chunks with `acceptWaveform()`, read the current
/// hypothesis with `partial()`, and finalize with `finish()`.
///
/// Chunking is an operational detail only: the transducer consumes whole
/// encoder windows as soon as enough fbank frames are available, so
/// different chunk sizes produce the same transcript. Word times come from
/// emitted-token frame stamps (4x encoder subsampling, 40 ms per frame);
/// `partial()` is the running hypothesis and may still change, `finish()`
/// flushes the tail window and is idempotent. Sequential use only (not
/// thread-safe). Move-only (it owns inference sessions); build with
/// `create()`.
class StreamingRecognizer {
 public:
  /// Default-constructs an empty recognizer with no model loaded. Prefer
  /// `create()`; every method on an empty recognizer returns an error.
  StreamingRecognizer();

  /// Load the streaming bundle rooted at `options.model_path` (the MANIFEST
  /// must declare architecture = sherpa-zipformer-streaming plus the
  /// encoder/decoder/joiner/tokens file names). Returns an error when the
  /// bundle is missing, misdeclared, or fails to load.
  static StatusOr<StreamingRecognizer> create(const Options& options = {});

  /// Feed one chunk of any length (resampled to 16 kHz mono internally) and
  /// decode every encoder window that became ready.
  Status acceptWaveform(const AudioBuffer& chunk);

  /// Current hypothesis without extra inference: text + per-word times from
  /// the emitted-token frame stamps.
  StatusOr<Transcript> partial() const;

  /// Flush the tail: emit the remaining fbank frames, run the final
  /// (zero-padded) encoder window, and return the final transcript.
  /// Idempotent — further calls return the same result without touching the
  /// model. `acceptWaveform()` after `finish()` is an error until `reset()`.
  StatusOr<Transcript> finish();

  /// Clear all state (features, encoder states, tokens) to start a fresh
  /// utterance on the same loaded model.
  void reset();

  StreamingRecognizer(StreamingRecognizer&&) noexcept;
  StreamingRecognizer& operator=(StreamingRecognizer&&) noexcept;
  ~StreamingRecognizer();

  StreamingRecognizer(const StreamingRecognizer&) = delete;
  StreamingRecognizer& operator=(const StreamingRecognizer&) = delete;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace asr
}  // namespace oa
