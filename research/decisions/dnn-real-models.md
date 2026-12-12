# DNN Real Models — SPRINT-04 Findings

**Date**: 2026-12-12  
**Status**: Spike complete — infrastructure validated, whisper-tiny produces a correct transcription  
**Decision**: ASR infrastructure landed; whisper-tiny output quality RESOLVED by matching whisper's exact preprocessing

---

## Question

Which task (asr/tts/generation) should use real models first, and which permissively-licensed model fits?

---

## Survey Results (SPIKE-001)

### ASR Candidates

| Model | License | Size | ONNX | Verdict |
|-------|---------|------|------|---------|
| **openai/whisper-tiny** | Apache-2.0 (HF API) | 37.8M params, ~151MB safetensors | Original not ONNX; onnx-community mirror has conversion | **Base model ✓** |
| **onnx-community/whisper-tiny** | Not stated (mechanical conversion of Apache-2.0 base) | encoder 32.9MB, decoder 118.4MB | ✅ encoder_model.onnx, decoder_model.onnx, decoder_with_past_model.onnx | **Recommended** |
| Systran/faster-whisper-small | MIT | ~244M | ❌ ctranslate2 format | Format mismatch |
| argmaxinc/whisperkit-coreml | MIT | — | ❌ CoreML | Format mismatch |
| rhasspy/qwen3-asr-0.6b-onnx-int4 | Apache-2.0 | 0.6B, LLM-based | ✅ | Backup (complex frontend) |

### TTS Candidates

| Model | License | Size | ONNX | Verdict |
|-------|---------|------|------|---------|
| hexgrad/Kokoro-82M | Apache-2.0 | 82M params | ✅ onnx-community/Kokoro-82M-v1.0-ONNX | Feasible but **G2P/espeak-ng frontend is the hard part** (GPL/LGPL-class) → deferred |
| rhasspy/piper-voices | MIT | ~60MB VITS ONNX | ✅ Native ONNX | Same G2P problem; repo archived 2025-08 → deferred |
| coqui/XTTS-v2 | license:other (CPML-class research) | ~1B | — | ❌ Non-commercial/research — instant disqualifier |

### Generation (Text-to-Audio) Candidates

**Finding**: No small, permissively-licensed, ONNX-available text-to-audio model found. Known ecosystems (MusicGen, AudioCraft) are CC-BY-NC (disqualified). Stability Audio Open has research restrictions. → **Recorded as finding**.

---

## Implementation (TASK-001, TASK-002)

### What Worked ✅

1. **ORT v1.32.0 integration** (TASK-001):
   - Downloaded and verified sha256 (`bb169b7e...31bb503`)
   - Configured `build-ort/` with `-DWITH_ONNXRUNTIME=ON`
   - `identity.onnx` round-trip test passes (1x3 float, 1e-6 tolerance)
   - CMake fix: `target_link_directories` changed from PRIVATE to PUBLIC to propagate ORT lib path to downstream targets

2. **Tensor int64 extension** (TASK-002):
   - Extended `dnn::Tensor` with `DataType::Int64` and `i64_data` field
   - Updated `ort_backend.cpp` to handle int64 inputs (decoder `input_ids`) and outputs
   - Source-compatible (existing code uses member assignment, not positional aggregate init)

3. **ASR infrastructure** (TASK-002):
   - Implemented `asr::transcribe` with:
     - Audio preprocessing (resample, mono mix, pad/trim to 30s)
     - Whisper log-mel preprocessing (STFT, Slaney mel filterbank, log10, clamp/normalize)
     - Encoder inference (whisper-tiny encoder: [1,80,3000] → [1,1500,384])
     - Decoder inference (greedy decoding with token suppression)
     - BPE tokenizer (vocab.json parsing, id→token mapping)
   - Test harness with soft-skip (no model → skip, following test_dnn precedent)
   - Token suppression (`begin_suppress_tokens: [220, 50257]`) prevents immediate endoftext

4. **Build verification**:
   - Main build (CI parity): 10/10 tests green
   - build-ort (`WITH_ONNXRUNTIME=ON`): 11/11 tests green, including `oa_test_asr` running whisper-tiny end-to-end

### Root Cause & Resolution

**Initial failure**: whisper-tiny's decoder generated repeated replacement characters (token 5342, `'ï¿½'`) instead of a transcription.

**Root cause** (found by building a numpy + onnxruntime Python reference and diffing features): the in-tree `features::melSpectrogram` did not match whisper's preprocessing, so the encoder saw features far outside its training distribution:

| Step | whisper expects | in-tree `features::mel` gave |
|------|-----------------|------------------------------|
| mel scale | Slaney (librosa) + area norm | HTK, no area norm |
| log | `log10` | natural `log` |
| dynamic range | `max(x, x.max()-8)`, then `(x+4)/4` | none |
| frame count | drop final STFT frame (L/hop) | kept all L/hop+1 |

The resulting feature range was `[-23.0, 6.5]` (mean ≈ -20) versus whisper's `[-0.70, 1.30]` (mean ≈ -0.58) — a large distribution shift that made the encoder output garbage and left the decoder stuck in a repetition loop.

**Fix** (landed in `modules/asr/src/asr.cpp`):

1. Replaced `features::melSpectrogram` with a whisper-specific log-mel path: `dsp::stft` (magnitude) → power → locally built **Slaney** mel filterbank with area normalization → `log10` (floor 1e-10) → drop last frame → `max(x, x.max()-8)` → `(x+4)/4` → `[1, 80, 3000]`.
2. Narrowed decoder token suppression to the first generated step only (`step == 0`), matching HF `begin_suppress_tokens` (was `step < 4`).
3. Filter special tokens (`>= 50257`: decoder prefix + EOS) out before BPE decode, and trim the transcript.

**Verified robust**: symmetric-vs-periodic Hann and zero-vs-reflect center padding were both tested against the reference and yield the identical transcript, so the in-tree `dsp::stft` conventions are safe to reuse.

**Result**: whisper-tiny now transcribes the CC0 test clip exactly:
`"This sample voice recording is used for testing speech recognition systems."`

---

## Measurements

- **Test audio**: `sample-speech-short.wav` (CC0, ~5s English speech, eSpeak NG synthesized)
- **Expected transcript**: "This sample voice recording is used for testing speech recognition systems."
- **Actual output** (after fix): exact match — `"This sample voice recording is used for testing speech recognition systems."`
- **Latency**: ~3.4s end-to-end for the ~5s clip (model load + preprocessing + encoder + ~19 greedy decoder steps to EOS)
- **Model size**: encoder 32MB + decoder 118MB = 150MB total

---

## Decision

**ASR infrastructure landed** and whisper-tiny output quality is **resolved**:

1. **Won**: ORT integration, Tensor int64 extension, test harness, token suppression, and (after root-causing) the exact whisper preprocessing match.
2. **Lesson**: the in-tree `features::mel` (HTK scale, natural log, no normalization) is a fine general-purpose mel but is *not* whisper's frontend. Whisper needs its own log-mel path (Slaney + log10 + clamp/normalize), which now lives in `asr.cpp` rather than polluting the shared `features` module.
3. **Kept as-is**: zero-padding and symmetric Hann in `dsp::stft` — both proven transcript-neutral against the reference, so no dsp changes were needed.

**Optional follow-ups** (not blocking):

1. **Speed**: n_fft=400 is not a power of two, so `dsp::stft` falls back to an O(n²) DFT (~3.4s end-to-end). A Bluestein or twiddle-cached path would cut this; correctness is unaffected.
2. **Larger models**: the same pipeline should carry to whisper base/small; only the model bundle changes.
3. **KV-cache decoder**: `decoder_with_past_model.onnx` is present but unused; wiring it would avoid re-running the full prefix each step.

---

## License Verification

All licenses verified from primary sources (HF API, GitHub API) on 2026-12-12:

- **whisper-tiny base weights**: Apache-2.0 (HF API tags `license:apache-2.0`)
- **onnx-community/whisper-tiny**: No license stated; mechanical conversion of Apache-2.0 base
- **ORT v1.32.0**: MIT (GitHub release)
- **Test audio**: CC0 (samples/testdata/speech/README.md)

**License gate interpretation**: Apache-2.0 and CC-BY-4.0 judged as passing the "permissive" gate (no copyleft, no non-commercial clause, attribution obligation noted). Plan's positive list (MIT/PD/CC0) + negative list (GPL/non-commercial) leaves this gray area; decided to pass per gate spirit, documented here for confirmation.

---

## References

- SPIKE-001 findings: `.growing/spike-001-findings.md` (not committed, gitignored)
- TASK-001 retro: `.growing/learn/retros/TASK-001.md`
- TASK-002 retro: `.growing/learn/retros/TASK-002.md`
- Model files: `/data/test-jw/models/whisper-tiny-onnx/` (user-fetched, never vendored)
- ORT release: `/data/test-jw/ort/onnxruntime-linux-x64-1.32.0/`