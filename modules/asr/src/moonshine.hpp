#pragma once

// Moonshine (moonshine-voice) ASR path internals for oa::asr. Private to the
// module: the public surface stays Recognizer/transcribe, routed by the
// bundle MANIFEST `architecture = moonshine` key (TASK-273).

#include <oa/asr/asr.hpp>
#include <oa/dnn/dnn.hpp>

#include <string>
#include <vector>

namespace oa {
namespace asr {

/// tokenizer.bin reader (decode-only; the moonshine-voice bin-tokenizer
/// format): an optional 14-byte header {FF FF 'B' 'T' 'O' 'K', version=1,
/// encoding, count u32, unk u32} followed by length-prefixed token entries,
/// one per id in order (0 = empty token; <128 = one-byte length; else two
/// bytes with count = second*128 + first - 128). Unigram entries carry
/// trailing float scores, which decode never reads and this reader skips.
class MoonshineTokenizer {
 public:
  /// Loads <path>; missing file / bad magic / truncated entries are errors.
  Status load(const std::string& path);

  /// Ids → text; out-of-range ids contribute nothing; the "▁" space marker
  /// (U+2581) becomes a plain space. Trailing whitespace trimming is the
  /// caller's job.
  std::string decode(const std::vector<std::int64_t>& ids) const;

 private:
  std::vector<std::vector<std::uint8_t>> tokens_;
};

/// Single-segment Transcript assembly for the moonshine path (the model has
/// no timestamp tokens): the text spans the whole clip and words are
/// proportioned by character count.
Transcript moonshine_make_transcript(const std::string& text, double total_seconds);

/// Full moonshine pass over an already-loaded session pair:
/// encoder(raw waveform [+ ones mask]) → decoder loop (named cache inputs,
/// argmax per step, EOS stop) → moonshine_make_transcript. `audio` is
/// resampled to 16 kHz mono first; clip duration bounds the token budget.
StatusOr<Transcript> moonshine_transcribe(dnn::Session& encoder, dnn::Session& decoder,
                                          const MoonshineTokenizer& tokenizer,
                                          const AudioBuffer& audio,
                                          const std::string& vad_model_path);

}  // namespace asr
}  // namespace oa
