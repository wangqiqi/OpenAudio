#pragma once

// Module-private whisper log-mel front end (S-1 split out of asr.cpp). Not
// installed and not part of the public ABI: include from a module .cpp only.
//
// preprocessAudio turns a raw clip into the whisper log-mel tensor the ONNX
// encoder consumes (magnitude STFT -> Slaney mel -> log10 -> dynamic-range
// clamp -> (x + 4) / 4, padded/truncated to kMaxAudioSamples). When `mono_out`
// is non-null it also receives the mono 16 kHz clip so callers (the energy-VAD
// refinement) can reuse it instead of resampling a second time.

#include <oa/asr/asr.hpp>  // AudioBuffer / AudioFormat / StatusOr
#include <oa/dnn/dnn.hpp>  // dnn::Tensor

namespace oa {
namespace asr {

StatusOr<dnn::Tensor> preprocessAudio(const AudioBuffer& audio, AudioBuffer* mono_out);

}  // namespace asr
}  // namespace oa
