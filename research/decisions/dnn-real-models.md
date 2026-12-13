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
- **Latency**: ~3.4s end-to-end for the ~5s clip (model load + preprocessing + encoder + ~19 greedy decoder steps to EOS). *Superseded by the SPRINT-05 twiddle-table fix below — ~1.1s end-to-end now; the remaining time is model load + greedy decode.*
- **Model size**: encoder 32MB + decoder 118MB = 150MB total

---

## Decision

**ASR infrastructure landed** and whisper-tiny output quality is **resolved**:

1. **Won**: ORT integration, Tensor int64 extension, test harness, token suppression, and (after root-causing) the exact whisper preprocessing match.
2. **Lesson**: the in-tree `features::mel` (HTK scale, natural log, no normalization) is a fine general-purpose mel but is *not* whisper's frontend. Whisper needs its own log-mel path (Slaney + log10 + clamp/normalize), which now lives in `asr.cpp` rather than polluting the shared `features` module.
3. **Kept as-is**: zero-padding and symmetric Hann in `dsp::stft` — both proven transcript-neutral against the reference, so no dsp changes were needed.

**Optional follow-ups** (not blocking):

1. **Speed**: n_fft=400 is not a power of two, so `dsp::stft` falls back to an O(n²) DFT (~3.4s end-to-end). The twiddle-cached path **landed in SPRINT-05** (see below); a Bluestein chirp-z path (O(n log n)) **landed in SPRINT-09** for non-pow2 sizes ≥ 128 (see "Bluestein Chirp-z DFT: Landed" below); correctness is unaffected either way.
2. **Larger models**: the same pipeline should carry to whisper base/small; only the model bundle changes.
3. **KV-cache decoder**: `decoder_with_past_model.onnx` is present but unused. **Measured in SPRINT-06 and rejected as a standalone change** — it needs a second decoder session (+~427 ms load, since the with-past model takes `input_ids[batch,1]` and cannot prefill) that outweighs the ~2.5×/step decode saving for a single call. It only pays off with cross-call session reuse. See "KV-cache Follow-up" below.

---

## Speed Follow-up: Non-Pow2 DFT Twiddle Table (SPRINT-05)

**Date**: 2026-12-13  
**Status**: Landed — `internal::dft_magnitude` (the `dsp::stft` fallback for non-power-of-two `n_fft`) now uses a cached twiddle table.

### What was measured

Lap-timing the SPRINT-04 `transcribe` path put ~84% of a call in preprocessing. The cause: whisper's frontend uses `n_fft=400`, which is not a power of two, so `RealFft::setup` fails and `dsp::stft` falls back to `internal::dft_magnitude` — a naive DFT that recomputed a `cos`/`sin` pair for every `(k, t)` sample pair, i.e. O(n²) transcendentals per frame (~80k pairs × ~3000 frames for the 30 s whisper window).

### The fix

`dft_magnitude` now precomputes `e^{-2πi·j/n}` (`cos`/`sin` for `j = 0..n-1`) once per size into a thread-local table (mirroring the `RealFft` workspace pattern in `stft.cpp`) and indexes it by `(k·t) mod n` with an incremental wrap. The inner loop becomes table lookups + FMA only. The identity `e^{-2πi·kt/n} = e^{-2πi·((kt) mod n)/n}` makes this exact up to float rounding; reducing the angle up front keeps the argument small, so it is at least as accurate as the per-pair form.

### Why no golden regeneration was needed

The golden `kStftC` case (`n_fft=100`, this exact path) is pinned with a loose `5e-4` relative tolerance (`near_f`); the twiddle table shifts values by ~`1e-13` (angle-argument rounding only), far inside tolerance. `oa_test_golden` passes unmodified, and the whisper-tiny transcript is byte-identical. Per the repo rule, regeneration via `gen_golden.py` is only for deliberate behavior changes — this is a same-result speedup, so the baselines stand.

### Result (back-to-back A/B, same machine, same load)

| Stage | Before (naive) | After (twiddle) | Speedup |
|-------|----------------|-----------------|---------|
| preprocess | ~2776 ms | ~232 ms | **~12×** |
| end-to-end `transcribe` | ~3671 ms | ~1055 ms | **~3.5×** |

End-to-end is Amdahl-limited: model load, encoder run, and greedy decode are unchanged and now dominate. Measurement caveat recorded: on this shared machine, single-shot and cross-session absolute latencies are unreliable (a load spike to 30/32 inflated every CPU-bound stage), so the number of record is a back-to-back A/B ratio, not a cross-session comparison.

### Won / kept / deferred

- **Won**: the twiddle table — preprocess ~12×, transcript and goldens unchanged, one focused diff (`modules/dsp/src/fft.cpp`).
- **Kept as-is**: `RealFft` power-of-two path and the golden baselines; no public signature changed.
- **Deferred (not lost)**: Bluestein chirp-z for non-pow2 (O(n log n), higher complexity/risk) — **landed in SPRINT-09** (see "Bluestein Chirp-z DFT: Landed" below); the identical naive-DFT fallback in `complex_from_mono` (only `stft_complex`/capi use it, ASR does not); and the decoder KV-cache — **measured in SPRINT-06 and rejected as a standalone change** (it needs a second decoder session whose load cost outweighs the per-step saving; see the KV-cache follow-up below). Cross-call session reuse is the real lever.

---

## KV-cache Follow-up: Measured, Rejected Standalone (SPRINT-06)

**Date**: 2026-12-13  
**Status**: Spike — measured, decided **not** to land; real lever identified.

### Question

SPRINT-05 left greedy decode + decoder load as the dominant latency. The
obvious next lever was wiring `decoder_with_past_model.onnx` (KV-cache) so each
decoder step processes one new token instead of re-running the whole prefix.

### Measurement

ORT micro-benchmark on this machine (whisper-tiny bundle, CPU EP):

| Quantity | Value |
|----------|-------|
| `decoder_model.onnx` session load | ~390 ms |
| `decoder_with_past_model.onnx` session load (**extra**) | ~427 ms |
| full decoder step (`input_ids[1,T]`, T=10) | ~14.3 ms |
| with-past step (`input_ids[1,1]` + cached K/V) | ~5.7 ms (**~2.5× faster**) |

For an ~18-step decode: current = 18 full runs ≈ **258 ms**; KV-cache = extra
load + prefill + 17 cached steps ≈ **538 ms** → **net loss ≈ 280 ms**.

### Why it loses

The with-past model's `input_ids` is fixed at `[batch, 1]`, so it **cannot
prefill** — `decoder_model.onnx` must still be loaded to produce the first
step's logits and the initial cross/self-attention K/V. Two decoder sessions
means paying the ~427 ms second load on **every** `transcribe` call, which
dwarfs the ~8.7 ms/step decode saving. The number of `Session::run` calls is
unchanged (18 either way); the KV-cache only removes per-step *compute*, not
the per-call overhead or the cross-attention over the encoder frames.

### The real lever: cross-call session reuse

The per-step win is real (~2.5×) and the ~400 ms `model_load` is the single
biggest cost — but both only amortize if the ORT sessions live across calls.
That is a design change, not a drop-in:

- **Option A — explicit `Recognizer`/engine type** (model loaded once, many
  `transcribe` calls): cleanest, additive public API, no surprise. Preferred.
- **Option B — private `thread_local` session cache**: no API change, but
  implicit ~150 MB residency per calling thread.

Either unlocks repeated-call ASR at roughly **~0.45 s** (vs ~1.0 s today) and
makes the KV-cache a net win. **Option A landed in SPRINT-07** (see "Session
Reuse: `Recognizer` Landed" below); the ~0.45 s figure additionally needed the
KV-cache, which **landed opt-in in SPRINT-08** (see "KV-cache Decoder: Landed
Opt-in" below).

### Won / kept / deferred

- **Won**: a measured answer — KV-cache standalone is a loser; recorded so it
  is not re-attempted blindly.
- **Kept**: the single-session `transcribe` path unchanged (no regression).
- **Deferred**: the KV-cache (now only pays off on top of session reuse);
  Bluestein chirp-z — **landed in SPRINT-09**; the `complex_from_mono` fallback. Session reuse itself
  **landed in SPRINT-07** as Option A — see "Session Reuse: `Recognizer` Landed"
  below.

---

## Session Reuse: `Recognizer` Landed (SPRINT-07)

**Date**: 2026-12-13  
**Status**: Landed — Option A (explicit `Recognizer` type) implemented; the
one-shot `asr::transcribe` is now a thin wrapper over it.

### What landed

SPRINT-06 identified cross-call session reuse as the real lever (Option A
preferred over Option B). SPRINT-07 implemented **Option A**:

- **`asr::Recognizer`** (additive public class in `asr.hpp`):
  `Recognizer::create(Options)` loads the whisper encoder + decoder ONNX sessions
  and the BPE tokenizer once (~310 ms on the test machine) and returns a
  `StatusOr<Recognizer>`. `transcribe(AudioBuffer)` (non-const, future-proof for
  a KV-cache) reuses the loaded model for every call. Move-only; a public default
  ctor keeps it compatible with `StatusOr<Recognizer>`'s value-initialized error
  path (mirrors the `dnn::Session` pattern).
- **`asr::transcribe`** is now a thin wrapper — `Recognizer::create(options)` then
  `.transcribe(audio)` — so the one-shot path is behaviour-identical and the
  existing test doubles as a regression guard.
- **pimpl** (`struct Impl; unique_ptr<Impl>`) keeps `asr.hpp` header-light: no
  `dnn.hpp` or ORT types leak into the public header (AGENTS rule 3).

### Result

The `transcribe_wav` sample now reports load time separately from transcribe
time: model load ~314 ms (one-time) + transcribe ~677 ms on the CC0 clip. A
second and later `transcribe` on the same `Recognizer` skips the load, so
repeated-call ASR runs at ~0.68 s/call instead of ~1.0 s — the session-reuse
amortization the SPRINT-06 analysis predicted. The KV-cache
(`decoder_with_past_model.onnx`) now only pays off on top of this reuse and was
subsequently **landed opt-in in SPRINT-08** (see "KV-cache Decoder: Landed
Opt-in" below).

### Won / kept / deferred

- **Won**: Option A `Recognizer` — additive, behaviour-identical one-shot path,
  no public signature changed.
- **Kept**: the single-session `transcribe` path (now the wrapper), the whisper
  preprocessing, greedy decode.
- **Deferred**: Bluestein chirp-z — **landed in SPRINT-09** (see "Bluestein
  Chirp-z DFT: Landed" below); the `complex_from_mono` fallback. The KV-cache
  decoder, then a separate change, **landed opt-in in SPRINT-08** — see
  "KV-cache Decoder: Landed Opt-in" below.

---

## KV-cache Decoder: Landed Opt-in (SPRINT-08)

**Date**: 2026-12-13  
**Status**: Landed — `Options.kv_cache` opt-in flag; the with-past decoder is
loaded only when requested, so the default path is unchanged.

### What landed

SPRINT-07's `Recognizer` made cross-call session reuse the real lever, which
turned the previously-rejected KV-cache into a net win on top of that reuse
(the extra `decoder_with_past_model.onnx` load is amortized across calls).
SPRINT-08 landed it as an **opt-in** flag rather than a default:

- **`Options.kv_cache`** (additive `bool`, default `false`). When set,
  `Recognizer::create` also loads `decoder_with_past_model.onnx` into a second
  session (`impl->decoder_past`, `impl->decoder_past_ready`). Default `false`
  keeps the one-shot path's behaviour and latency unchanged — no extra load is
  paid unless the caller opts in.
- **`greedyDecodeKV`**: prefill the full decoder over the token prefix
  (`decoder_model.onnx` → first logits + all present K/V), then feed one token
  at a time through `decoder_with_past_model.onnx`, reusing cached self-attention
  key/values. The encoder K/V (derived from `encoder_hidden_states`) is fixed
  after prefill; only the decoder K/V is updated each step. Produces a
  **byte-identical** token sequence to `greedyDecode` (verified against a numpy
  + ORT reference during the spike, and pinned by the test).
- **`argmaxLastToken`** helper shared by both decode paths (behaviour-identical
  refactor of `greedyDecode`).

### Why opt-in, not default

The with-past model costs a second decoder session load (~427 ms measured in
SPRINT-06). For a single `transcribe` call that is a net loss; it only pays off
when the `Recognizer` is reused across many calls. Making it opt-in keeps the
one-shot `asr::transcribe` (and the default `Recognizer`) at today's latency
while letting repeated-call users opt into the faster decode.

### Result

A `Recognizer` created with `kv_cache=true` transcribes the CC0 clip to the
exact same text as the default path (pinned byte-for-byte by `test_asr`).

The per-step decode is ~2.5× faster (one token vs the whole prefix; SPRINT-06
measurement), so the end-to-end win grows with the number of decode steps. On
the ~5 s test clip the decoder is only a fraction of the call, so the win is
modest; on the 30 s clip the decoder dominates and the end-to-end transcribe is
~1.65× faster (same-process back-to-back median on the test machine — absolute
times are machine-dependent, and the machine is shared). A numpy + ORT reference
during the spike confirmed the token sequences are identical (MATCH True).

### Won / kept / deferred

- **Won**: opt-in KV-cache decode — additive `Options.kv_cache`, byte-identical
  transcript, default path untouched.
- **Kept**: the single-session `greedyDecode` path (default), the one-shot
  `asr::transcribe` wrapper, whisper preprocessing.
- **Deferred**: Bluestein chirp-z — **landed in SPRINT-09** (see below); the
  `complex_from_mono` fallback.

---

## Bluestein Chirp-z DFT: Landed (SPRINT-09)

**Date**: 2026-12-13  
**Status**: Landed — `dsp::dft_magnitude` gains a Bluestein chirp-z path for
non-power-of-two sizes ≥ 128; power-of-two sizes keep the `RealFft` path and
sizes < 128 keep the SPRINT-05 twiddle-table naive loop.

### What landed

SPRINT-05's twiddle table removed the O(n²) transcendentals from the non-pow2
fallback but left it quadratic (O(n²) table lookups per frame). SPRINT-09 changed
the asymptotics: for non-power-of-two `n ≥ 128`, `dft_magnitude` now runs a
**Bluestein chirp-z** transform — a linear convolution evaluated with two
length-`L` complex FFTs (`L` = next power of two ≥ 2n−1) — making it O(n log n):

- `X[k] = e^{-πik²/n} · Σ_m [x[m]·e^{-πim²/n}] · e^{+πi(k−m)²/n}`. The inner sum
  is the convolution of `a[m] = x[m]·chirp[m]` with the even kernel
  `b[j] = e^{+πij²/n}` (`b[−j] = b[j]`), read off at `k`; zero-padding both to `L`
  makes the circular convolution equal the linear one for `k ∈ [0, n)`.
- Magnitude-only output: since `|e^{-πik²/n}| = 1`, `|X[k]| = |conv[k]|`, so the
  output chirp is never formed — only the convolution magnitude is needed.
- Chirp angles are reduced mod 2n before `cos`/`sin` so large `m²` stays in a
  precisely representable range.
- Input chirp, kernel spectrum, FFT twiddles, bit-reversal and AVX2 stage twiddles
  are built once per `n` and cached `thread_local` (the `RealFft` pattern), so
  every frame after the first reuses them.
- Dispatch in `dft_magnitude`: `n ≥ 128 && !is_pow2(n)` → Bluestein; otherwise the
  existing `RealFft` (pow2) / twiddle-naive (`n < 128`) paths. The threshold keeps
  the golden `n_fft=100` case on the naive path and avoids FFT setup overhead
  where it would exceed the naive cost.

`dsp::stft` and the streaming STFT both call `dft_magnitude`, so batch and stream
spectrograms stay bit-identical to the twiddle path (same function, same result).
`dft_magnitude` is internal (`src/fft.hpp`), so no public signature changed.

### Result

Correctness — the float magnitude output is **bit-identical** (max abs diff = 0.0)
to an independent double-precision naive DFT for n ∈ {129, 200, 333, 400, 500,
777, 1000, 1023, 2049}, on both the AVX2 and the scalar path. The whisper-tiny
transcript through the full ASR pipeline is unchanged (`oa_test_asr` passes), and
both build trees are green (main 10/10, ORT 11/11).

Speed — back-to-back A/B against a faithful replica of the pre-Bluestein
twiddle-table naive DFT (same process, min of 3 interleaved rounds):

| n | Bluestein | twiddle-naive | speedup |
|-----|-----------|---------------|---------|
| 200 | 4.5 µs | 18.3 µs | ~4.0× |
| 400 | 9.4 µs | 71.1 µs | ~7.5× |
| 500 | 17.4 µs | 142.3 µs | ~8.2× |
| 800 | 20.2 µs | 282.2 µs | ~14.0× |

The end-to-end ASR win is modest because the pipeline is decode-dominated and
SPRINT-05 already shrank preprocess; the Bluestein gain is concentrated in the
non-pow2 DFT that whisper's `n_fft=400` frontend drives.

### Won / kept / deferred

- **Won**: Bluestein chirp-z — O(n log n) for non-pow2 ≥ 128, bit-identical
  output, whisper transcript unchanged, one focused diff (`modules/dsp/src/fft.cpp`)
  plus a permanent regression test against a reference STFT.
- **Kept**: the `RealFft` pow2 path; the SPRINT-05 twiddle-table naive loop as the
  fallback for `n < 128` (pins the golden `n_fft=100` case); the golden baselines.
- **Deferred**: the `complex_from_mono` inline O(n²) complex DFT fallback (only
  `stft_complex`/capi use it, ASR does not) — still deferred by design.

---

## License Verification

All licenses verified from primary sources (HF API, GitHub API) on 2026-12-12:

- **whisper-tiny base weights**: Apache-2.0 (HF API tags `license:apache-2.0`)
- **onnx-community/whisper-tiny**: No license stated; mechanical conversion of Apache-2.0 base
- **ORT v1.32.0**: MIT (GitHub release)
- **Test audio**: CC0 (samples/testdata/speech/README.md)

**License gate interpretation**: Apache-2.0 and CC-BY-4.0 judged as passing the "permissive" gate (no copyleft, no non-commercial clause, attribution obligation noted). Plan's positive list (MIT/PD/CC0) + negative list (GPL/non-commercial) leaves this gray area; decided to pass per gate spirit, documented here for confirmation.

---

## whisper-tiny_timestamped Bundle: Landed for Alignment (SPRINT-16)

### What landed

- **fp32 bundle downloaded 2026-12-13** from
  [onnx-community/whisper-tiny_timestamped](https://huggingface.co/onnx-community/whisper-tiny_timestamped)
  into `/data/models/whisper-tiny-timestamped/` (user-directed location; never
  vendored, consumed via `OPENAUDIO_ASR_MODEL_DIR`): `encoder_model.onnx`
  32,894,434 B · `decoder_model.onnx` 118,423,329 B ·
  `decoder_with_past_model.onnx` 113,666,902 B, plus generation/preprocessor/
  tokenizer configs. `SHA256SUMS` in the same directory pins every member.
- `.scratch/align-proto/check_assets.py` verifies the sums, loads all three
  ONNX files through onnxruntime `CPUExecutionProvider`, and asserts identity:
  the bundle's `generation_config.json` carries the official whisper-tiny
  alignment heads `[[2,2],[3,0],[3,2],[3,3],[3,4],[3,5]]` (cross-checked
  against openai/whisper `__init__.py` and openai/whisper-tiny
  generation_config.json). Verified PASS on 2026-12-13 (TASK-233).
- **Output counts measured on load** (baseline bundle was 1 / 17 / 17):
  encoder 1 · decoder_model **21** · decoder_with_past_model **13** — the
  delta is the exposed cross-attention signal that the forced-alignment
  prototype (TASK-234/235) consumes. Full output-name inventory lands in
  `research/spikes/forced-alignment.md` at TASK-234.

### License

- **whisper-tiny base weights**: Apache-2.0 per HF tags (recorded above);
  the openai/whisper GitHub repo is MIT. Both permissive; no conflict.
- **onnx-community/whisper-tiny_timestamped**: **no license tag, no README
  license statement** (HF page checked 2026-12-13) — same situation as
  onnx-community/whisper-tiny, treated as a mechanical conversion of the
  permissive base. Identity is pinned by `SHA256SUMS`, **not by name**:
  same-named "_timestamped" assets exist that are NOT permissive
  (e.g. CC-BY-NC variants) — downloading by name alone would be unsafe.

---

## References

- SPIKE-001 findings: `.growing/spike-001-findings.md` (not committed, gitignored)
- TASK-001 retro: `.growing/learn/retros/TASK-001.md`
- TASK-002 retro: `.growing/learn/retros/TASK-002.md`
- Model files: `/data/models/whisper-tiny-timestamped/` (fp32 bundle for the
  SPRINT-16 alignment spike; user-fetched 2026-12-13, never vendored). The
  SPRINT-04 path `/data/test-jw/models/whisper-tiny-onnx/` is machine-local
  and no longer exists — history retained in the text above.
- ORT release: `/data/test-jw/ort/onnxruntime-linux-x64-1.32.0/`