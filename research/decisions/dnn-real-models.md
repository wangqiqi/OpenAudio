# DNN Real Models — SPRINT-04 Findings

**Date**: 2026-12-12  
**Status**: Spike complete — infrastructure validated, preprocessing refinement needed  
**Decision**: ASR infrastructure landed; whisper-tiny output quality blocked on preprocessing match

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
     - Mel spectrogram computation (in-tree `features::melSpectrogram`)
     - Encoder inference (whisper-tiny encoder: [1,80,3000] → [1,1500,384])
     - Decoder inference (greedy decoding with token suppression)
     - BPE tokenizer (vocab.json parsing, id→token mapping)
   - Test harness with soft-skip (no model → skip, following test_dnn precedent)
   - Token suppression (`begin_suppress_tokens: [220, 50257]`) prevents immediate endoftext

4. **Build verification**:
   - Main build: 10/10 tests green (no regression)
   - build-ort: 10/10 tests green (including test_dnn ORT branch)

### What Didn't Work ❌

**Whisper-tiny output quality**: Decoder generates repeated replacement characters (token 5342, `'ï¿½'`) instead of useful transcription.

**Root cause**: Preprocessing pipeline doesn't match whisper's exact expectations:

1. **Mel normalization**: Current implementation uses `power=true` (power spectrogram) + `log_mel=true` (log10). Whisper may require different scaling or normalization.
2. **STFT details**: n_fft=400 is not power-of-2, falls back to direct DFT (correct but potentially different numerical precision).
3. **Feature scaling**: Whisper training may use specific scaling factors not present in current implementation.
4. **Padding method**: Whisper uses reflect padding; current implementation uses zero padding (center=true).

**Debugging evidence**:
- Encoder output shape correct: [1, 1500, 384]
- Encoder output range reasonable: min=-9.5, max=28.1
- Decoder accepts inputs but produces meaningless output
- Token suppression works (prevents immediate endoftext) but decoder gets stuck in repetition loop

---

## Measurements

- **Test audio**: `sample-speech-short.wav` (CC0, 4s English speech, eSpeak NG synthesized)
- **Expected transcript**: "This sample voice recording is used for testing speech recognition systems."
- **Actual output**: Repeated `'ï¿½'` characters (replacement characters)
- **Latency**: 5.92s total for 4s audio clip (includes model loading, preprocessing, encoder, 128 decoder steps)
- **Model size**: encoder 32MB + decoder 118MB = 150MB total

---

## Decision

**ASR infrastructure landed** as a spike finding:

1. **Won**: ORT integration, Tensor int64 extension, test harness, token suppression mechanism
2. **Lost**: Whisper-tiny output quality (preprocessing mismatch)
3. **Reason**: The in-tree mel/STFT implementation doesn't precisely match whisper's preprocessing pipeline. Matching requires:
   - Studying openai/whisper's exact `log_mel_spectrogram` implementation
   - Matching reflect padding, mel filterbank details, normalization
   - Possibly adding whisper-specific preprocessing options to the features module

**Next steps** (not in SPRINT-04 scope):

1. **Precise preprocessing match**: Research whisper's original code, add whisper-specific options if needed
2. **Validation toolchain**: Install onnxruntime Python package, use transformers library to generate reference outputs
3. **Alternative models**: Try sherpa-onnx pre-built models (may be easier to integrate) or use whisper.cpp as reference implementation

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