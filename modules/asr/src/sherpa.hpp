#pragma once

// sherpa-onnx transducer ASR path internals for oa::asr. Private to the
// module: the public surface stays Recognizer/transcribe, routed by the
// bundle MANIFEST `architecture = sherpa-zipformer-transducer` key (TASK-274).
//
// The pipeline mirrors the upstream sherpa-onnx offline transducer recognizer
// (v2.0.x): a kaldi-style 80-dim fbank front end (kaldi-native-fbank v1.23
// semantics: povey window, 0.97 pre-emphasis with the d[0] *= 1-p variant,
// DC-offset removal, reflected edges for snip_edges=false, HTK mel scale
// 20..7600 Hz, log clamped at FLT_EPSILON), one full-utterance encoder pass,
// then a per-frame decoder/joiner greedy loop that may emit several tokens
// per frame until it hits the blank.

#include <oa/asr/asr.hpp>
#include <oa/dnn/dnn.hpp>

#include <string>
#include <vector>

namespace oa {
namespace asr {

/// tokens.txt reader (sherpa-onnx format: one "<symbol> <id>" per line,
/// whitespace-separated). Decode-only: ids map back to symbols, and the BPE
/// space marker "▁" (U+2581) becomes a plain space.
class SherpaTokenizer {
 public:
  /// Loads <path>; missing file, empty file, duplicate ids or an id that is
  /// not a contiguous non-negative integer are errors.
  Status load(const std::string& path);

  /// Ids → text; out-of-range ids contribute nothing.
  std::string decode(const std::vector<std::int64_t>& ids) const;

 private:
  std::vector<std::string> tokens_;
};

/// Full sherpa transducer pass over already-loaded sessions: 16 kHz mono
/// resample → kaldi fbank → encoder once → greedy decoder/joiner loop →
/// single-segment Transcript with character-proportioned words (the model
/// carries no timing information beyond frame counts).
StatusOr<Transcript> sherpa_transcribe(dnn::Session& encoder, dnn::Session& decoder,
                                       dnn::Session& joiner,
                                       const SherpaTokenizer& tokenizer,
                                       const AudioBuffer& audio);

}  // namespace asr
}  // namespace oa
