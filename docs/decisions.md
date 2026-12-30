# OpenAudio decision summary

This file is the committed ledger of **key design decisions behind shipped
behaviour**: for each decision, what was chosen, what lost, what it costs,
and where it shipped. Full research records (surveys, spike data,
comparisons) historically lived in the maintainer-local `.growing/research/`
directory — intentionally not part of this repository (see AGENTS.md hard
rule 6); that local-only copy is no longer available. This file is the
public, recoverable substitute: decisions plus the facts that decided them,
not research-process data. Per-feature behaviour is documented in
[modules.md](modules.md), [gui.md](gui.md), [annotation.md](annotation.md)
and the [CHANGELOG](../CHANGELOG.md).

## Time-stretch / pitch-shift — WSOLA, not a phase vocoder

- **Decision:** ship WSOLA as `dsp::time_stretch` (change duration without
  moving pitch; rate 1 returns the input bit for bit; multichannel keeps one
  timing) and `dsp::pitch_shift` (duration-preserving).
- **Rejected alternative:** a phase vocoder — prototyped first and "lost on
  timbre and on polyphonic material".
- **Cost:** the timbre/polyphonic loss on record is the bar any second engine
  must beat, not repeat. WSOLA is clean to 0.25x–3x; rates beyond that range
  stay a deferred option behind the same signature. `pitch_shift` holds
  ±1.4 cents on a synthetic 20-partial tone.
- **Status:** base WSOLA shipped in v0.9.0; transient protection extended in
  v1.0.1 (onset-locked slow-down, transient-aware window switching — clean
  to 0.25x~3x, goldberg integration test; `pitch_shift` spot-checked
  ±2 octaves).

## dnn real models — whisper-tiny through `oa::dnn`

- **Decision:** real inference goes only through the `oa::dnn` compat layer;
  the ORT backend lives in a private `.cpp` behind `WITH_ONNXRUNTIME`
  (never the default build), pinned by a 1x3 identity-model test. asr runs
  whisper-tiny end-to-end: exact-match log-mel frontend, encoder/decoder
  sessions, BPE tokenizer, greedy decode.
- **Rejected alternatives:** reimplementing an inference engine (forbidden,
  AGENTS.md hard rule 4); TTS on the default stack (its G2P/espeak-ng
  frontend is GPL/LGPL-class — deferred); a small permissive ONNX generation
  candidate (none found — recorded as a finding).
- **Cost:** ORT is an opt-in external dependency; tests and samples
  soft-skip when the model bundle is absent. The optimisations this path
  forced along the way are part of its price: cached-twiddle non-pow2 DFT
  (~12× preprocess, ~3.5× end-to-end), Bluestein chirp-z for `n_fft=400`
  (~7.5×, bit-identical output), session reuse via `asr::Recognizer`
  (~1.0 s → ~0.68 s per repeated call).
- **Status:** ORT backend shipped in v1.0.1; whisper-tiny end-to-end in
  v1.2.0; model families (timestamps, silero VAD, sherpa zipformer offline +
  streaming, piper voices) in v1.9.0.

## `imshow` X11 backend — dlopen in-tree, headless → `NotImplemented`

- **Decision:** `highgui::imshow` / `waitKey` get a Linux X11 backend that
  loads Xlib via `dlopen` — in-tree, no link-time dependency; windows are
  reused by name; `waitKey` pumps events for the requested delay and returns
  the X keysym (or -1).
- **Rejected alternatives:** a link-time X11 dependency (the default build
  must stay X11-free); heavier viz stacks (in-tree first).
- **Cost:** Linux/X11 only — a missing display reports `NotImplemented`, so
  headless CI and the macOS/Windows builds soft-skip.
- **Status:** shipped in v1.0.1.

## `oa::gui` window backend — private X11 (`run_x11`)

- **Decision:** `oa::gui` grows its own X11 backend — a `run_x11` event loop
  (posted-message dispatch, `XPutImage` blit, `WM_DELETE_WINDOW`,
  ConfigureNotify resize), a pure keysym→ASCII input mapper (Ctrl+letter
  compresses to its C0 code), and the `on_tick` timer hook as the sanctioned
  timer channel; no display → `NotImplemented`. No event-loop code is shared
  with highgui: the two backends run different event models (gui's
  message-driven widget loop vs highgui's per-`waitKey` pump).
- **Rejected alternatives:** sharing highgui's backend or extracting shared
  event-loop code between the two — deferred until a third consumer exists.
- **Cost:** deliberate duplication of the event loop. Fact update after
  SPRINT-003 (v1.10.0): the dlopen/dlsym mechanics are now shared through
  `internal/oa_internal/x11_dlopen.hpp` (TASK-329), and `run_x11` dispatches
  through a module-private `WindowBackend` interface (TASK-330) — so a future
  second backend (Wayland, Win32) implements that interface (ADR first).
  What stays private per backend is the loop and input mapping.
- **Status:** shipped in v1.5.0 (SPRINT-11, with `annotator --window` /
  `player --window`); converged in v1.10.0 (SPRINT-003). See
  [gui.md](gui.md).

## Multichannel STFT — per-channel API, mono path untouched

- **Decision:** per-channel transforms — `stft_channels` /
  `stft_complex_channels` return one spectrogram per input channel (no
  downmix; each entry is exactly what the mono transform gives for that
  channel alone) and `istft_channels` inverts them to an interleaved
  multichannel buffer.
- **Rejected alternatives:** downmixing to mono (destroys per-channel
  information); redesigning the mono transform signatures (public API
  stability — mono output is golden-pinned and must not move).
- **Cost:** multichannel is N mono transforms sharing one
  "padded mono → spectrum" kernel — cost and memory scale linearly with
  channel count; no cross-channel optimisation.
- **Status:** shipped in v0.9.0 (C API `oa_stft_channels` /
  `oa_stft_complex_channels` / `oa_istft_channels` in the same release).

## PNG in-tree deflate — two whole-image filter strategies + palette

- **Decision:** `imwrite` PNGs go through an in-tree deflate encoder
  (`highgui/deflate.cpp`: LZ77 with lazy matching, dynamic Huffman blocks,
  zlib-wrapped). Each image is encoded under **two whole-image scanline
  filter strategies** — unfiltered, and per-row smallest-sum — and the
  smaller stream is kept. At ≤256 colours a `PLTE` index stream is emitted
  when it beats truecolor.
- **Rejected alternatives:** vendoring zlib or libpng (hard rule 1: in-tree
  first); the classic per-row minimum-sum rule alone — it left colormap
  images 13 % larger.
- **Cost:** an owned encoder is permanent maintenance surface; encoding is
  single-threaded (~10 ms for 640x360); large images need manual 1 MiB IDAT
  chunking.
- **Status:** deflate shipped in v0.9.0 (`oa_mel.png` 692 KB → 61 KB);
  palette PNGs in v1.0.1 (mel 66 KB → 47 KB, pixel-identical).

## Annotation formats — JSON v2 source of truth + TextGrid / RTTM / CTM

- **Decision:** the native source of truth is the in-tree **JSON v2**
  format (lossless, deterministic key order); Praat **TextGrid**, NIST
  **RTTM** and NIST **CTM** are lossy projections for interchange; the v1
  line format is a read-only compat path.
- **Rejected alternatives:** TextGrid-as-native (lossy for LabelSet and
  meta); adopting ELAN / Label Studio / CVAT formats (closed or
  third-party-controlled — ideas absorbed, zero code imported).
- **Cost:** every interchange format drops information (TextGrid drops
  LabelSet and meta; RTTM keeps only `meta["side"]`; CTM keeps numeric
  `meta["confidence"]`); importers stay permissive — unknown labels are
  accepted, not rejected.
- **Status:** shipped in v1.4.0 (model + four formats + editor + `annotator`
  sample). See [annotation.md](annotation.md).

## Char-level forced alignment — route A no-production, route B only in-tree

- **Decision:** the annotator `--asr` prefill distributes transcript words
  over VAD speech time (character-count weighted) and snaps each internal
  word boundary to the nearest energy valley (`oa::analysis::energyValleys`,
  within 0.15 s) — **route B**, a heuristic correction aid, not an
  alignment. **Route A** (whisper cross-attention word alignment) is
  adjudicated **no production** and archived.
- **Rejected alternative:** route A3 — the `whisper-tiny_timestamped`
  bundle exposes `cross_attentions.0..3` in-graph (post-softmax), zero
  torch and no graph surgery; the official alignment heads land on layers
  2–3.
- **Cost:** the zero-torch prototype measured **201.8 ms** overall
  word-start MAE against two CC0 goldens (110.0 ms continuous speech /
  293.6 ms pause-dense — tiny-model attention smears into pauses): inside
  the frozen 200–500 ms no-production band, 1.8 ms above the line;
  thresholds were not relaxed. Route B is heuristic — boundary candidates,
  not an alignment guarantee. A restart would point the same prototype at
  whisper-base/small.
- **Status:** route B shipped in v1.7.0 (SPRINT-13); route A adjudicated
  v1.8.1 (SPRINT-16, documentation-only). See [annotation.md](annotation.md).

## Chunked streaming decode — `ChunkedReader` pull API + frozen whole-buffer caps

- **Decision:** 对「>1 GiB 合法音频被拒 + 成功路径双峰值」（SPRINT-013，2026-12-30）的
  两层回答：
  1. **新增流式消费路径**：`oa::audiocodecs::ChunkedReader`（新公开头
     `stream.hpp`，additive 非破坏）——pull 模型分块解码：`open_file` /
     `open_memory` + `read_next()`（EOF = `ok()` + 空 `AudioBuffer`，core 不新增
     `StatusCode`）；chunk 尺寸调用方指定 `[1, 2^20]` 帧（默认 8192 ≈ 64 KB
     立体声 44.1 kHz，约 0.19 s）；支持 WAV/MP3/OGG（AIFF/FLAC/Opus → `NotImplemented`，
     排除记录见下）；可移动不可拷贝（持有解码器状态，`StatusOr<T>` 要求可移动）；
     与整缓冲解码**数值恒等** = 同一解码器调用同序执行（单测逐样本断言）。
  2. **双峰值根治（既有路径，行为零变化）**：FLAC/OGG/Opus 三个「累积 vector →
     预分配 `AudioBuffer` → 拷贝」表面（审计表）改为「累积 → 新增 additive
     `AudioBuffer::adopt(std::vector<float>&&, int, AudioFormat, std::size_t offset = 0)` O(1) 窃取堆缓冲」。
     峰值从 ~2.5×S（累积瞬时 + 双缓冲 + memcpy）降到 ~1.5×S（单累积瞬时）；
     代价 = capacity 残留 ≤2× 最终尺寸（API 不可见、仅内存、与任何 std::vector
     使用者同界）——不引入 shrink（`shrink_to_fit` 的终态 realloc-copy 会重造
     2× 瞬时）。`adopt` 契约：`[offset, offset + frames × num_channels) ⊆ pcm`
     （offset 默认 0；Opus pre-skip 以非零 offset 跳过前端静默区，避免切片拷贝
     重造双峰），违反 = `invalid_argument`（与 `resize` 的编程错误风格一致）。
  3. **帽语义冻结**：整缓冲 API（`read`/`decodeMemory`/`read_*_file`）的
     SPRINT-010/011 契约原样保留——1 GiB PCM 帽 + 64 MB stb setup 帽 +
     `OutOfMemory` 点名数值（钉住测试原样通过 = 证明）；**`ChunkedReader` 无
     PCM 帽**——chunk 是真实解码数据，分配受「输入尺寸 × 编码比率」构造性有界，
     敌意小文件无法用声明膨胀分配（原始 OOM 类 = 声明驱动预分配：
     Xing/STREAMINFO/granule）；chunk 尺寸调用方有界。未来威胁模型若需上限，
     文档化升级路径 = 输入比例界（size × K），现在不采纳（YAGNI + 待测量）。
- **逐表面分配审计（7 构造点，2026-12-30 实码核对）：**

  | 位置 | 表面 | 帧数来源 | 分配形态 | 峰值剖面 | 分类 |
  |------|------|----------|----------|----------|------|
  | wav_io.cpp:207 | decode_wav_bytes | 校验驱动（文件字节有界） | 预分配 + 直接解码 | 文件 + PCM | 校验驱动，无双峰 |
  | wav_io.cpp:281 | read_wav_streaming | 校验驱动 | 预分配 + 64KB 块就地解码 | PCM + 64 KB | 校验驱动，无双峰 |
  | aiff_io.cpp:297 | AIFF | 校验驱动 | 预分配 + 直接解码 | 文件 + PCM | 校验驱动，无双峰 |
  | mp3_io.cpp:49 | drain_drmp3 | 声明驱动（Xing/流信息） | 预分配 + 直接解码 + `got==total` 校验 | PCM ≤1 GiB | 声明驱动，1 GiB 帽兜底，无双峰 |
  | flac_io.cpp:129 | finish | 解码累积（`pcm.size()`） | 累积 + 预分配 + 拷贝 | 2×PCM + 拷贝 | **双峰面** |
  | ogg_io.cpp:108 | drain_stb_vorbis | 解码累积 | 累积 + 预分配 + 拷贝 | 2×帽 + 拷贝 | **双峰面** |
  | opus_io.cpp:265 | finish_opus | `min(granule 声明, 累积)` | 累积 + 预分配 + 部分拷贝 | 2×PCM + 拷贝 | **双峰面** |

  `AudioBuffer` 内部（audio_buffer.cpp）：`data_` = `shared_ptr<vector<float>>`；
  `resize()` 恒 `make_shared<vector<float>>(num_samples(), 0.f)` 全新精确尺寸零填充
  （不保留旧数据、无 capacity 残留）→ 增量构建不可行，adopt-steal 是双峰正解。
- **Rejected alternative:**
  - **callback 推模型**（`read_streamed(src, callback)`）——库侧节奏 + callback
    异常边界复杂度；pull 模型调用方控节奏、天然可测、StatusOr 契约更简单。
  - **调大整缓冲帽**（如 4 GiB）——声明驱动 DoS 面按比例扩大（2397 字节 crafted
    MP3 曾达 4.43 GB RSS）；与冻结契约冲突。
  - **`AudioBuffer::resize()` 增量构建**——resize 恒全新分配 + 零填充（实码核对），
    每次调用丢数据，不可行。
  - **adopt + 终态 `shrink_to_fit`**——shrink 的 realloc-copy 重造 2× 瞬时，
    否定根治目标。
  - **FLAC/Opus 流式同做**——libFLAC callback 模型与树内 opus walker 可分块，
    但属第二批（SPRINT-014 候选）；本 sprint 对二者只做 adopt 双峰根治（无新 API）。
  - **capi 镜像先行**——C++ 面未稳；C ABI 镜像待面冻结后（SPRINT-014 候选）。
- **Cost:** capacity 残留 ≤2× 最终尺寸（仅内存、API 不可见、已文档化）；每个 OGG
  `ChunkedReader` 持 64 MB stb setup 缓冲（mmap 零触碰，实测 RSS ≈ 0，同
  SPRINT-011 机制）；可移动不可拷贝；仅 WAV/MP3/OGG（AIFF/FLAC/Opus →
  `NotImplemented`，已记录排除）；`open_memory` 要求调用方保证输入缓冲寿命
  覆盖 reader（同 stb 契约）；流式路径无帽 = 超大合法文件的内存消耗由调用方的
  chunk 尺寸与消费节奏决定（文档化）。
- **Status:** SPRINT-013 规划冻结（2026-12-30，用户批准范围）；实现 TASK-360..363；
  整缓冲帽契约（1 GiB / 64 MB / OutOfMemory needle）长期有效——本 ADR 不改动它；
  流式路径出货版本随 CHANGELOG 记录。