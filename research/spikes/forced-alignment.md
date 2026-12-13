# SPIKE:强制对齐可行性(whisper-tiny token 时间戳)

**Date**: 2026-12-13
**Status**: Spike complete — 只读调研;结论:当前导出拿不到 token 时间戳,
词级对齐需要「带 cross-attention 输出的 decoder 重导出」或留在启发式
**Scope**: 零生产代码;本文档 + 下 sprint TASK 草案

---

## 问题

标注编辑器(v1.6.0 候选)的预标注目前把 `oa::asr` 的文本按**字符数加权**摊到
VAD 语音段上(`samples/annotator/annotator.cpp:17-18`,
`docs/annotation.md:118`),文档明言这是 *correction aid, not an alignment*。
要让预标注真正可用,需要词级(或 token 级)时间戳——即强制对齐。问题:
whisper-tiny + 现有 ORT 基建,能不能拿到?代价多大?

## 实测事实(本机,只读)

1. **`oa::asr::Transcript` 只有 `text`**(`modules/asr/include/oa/asr/asr.hpp:22-25`),
   无 token/时间戳字段。
2. **decoder 图输出清单**(`decoder_model.onnx`,onnx-community/whisper-tiny 包,
   `/data/test-jw/models/whisper-tiny-onnx/`,ORT InferenceSession 实查):
   - `logits [B, T_dec, 51865]`
   - `present.{0..3}.decoder.key/value`(自注意力 KV 缓存)
   - `present.{0..3}.encoder.key/value`(cross-attention KV 缓存)
   - **没有** cross-attention 权重、**没有** decoder hidden states。
   → KV 缓存只是 K/V 张量;要算注意力权重还缺 Q 侧(decoder hidden),图里
   不暴露,**当前导出在图层面拿不到任何对齐信号**。
3. encoder 只输出 `last_hidden_state [1,1500,384]`(30 s @ 100 帧/s → 1500 帧,
   每帧 10 ms 粒度可用)。
4. `dnn::Session` 已支持按名选输出(`output_names`,`dnn.hpp:50,63`)——图里
   有的话,树内取额外输出**无结构障碍**,不用改 dnn 层。
5. 本机 python 环境只有 `onnxruntime`,**无 torch/transformers/onnx 包**——
   任何重导出都要先建离线环境(pip 装 torch+transformers,~GB 级下载)。

## 路线对比

| 路线 | 做法 | 精度上限 | 代价 | 判定 |
|------|------|----------|------|------|
| **A. cross-attention 对齐**(whisperX 式) | 重导出 decoder 带 4 层 cross-attn 权重输出;逐生成 token 取注意力→帧分布,词内 token 聚合 + DP/Viterbi 切词边界 | 词级 ±1~2 帧(10–20 ms) | 离线重导出(torch+transformers 环境 + 自定义 forward 加图输出);树内 asr 增 `align()` 路径吃额外输出 | **唯一能到词级的路线;可行性未实证(本机无 torch 环境)** |
| **B. 启发式增强** | 保留字符加权,但在 VAD 段内用帧能量谷(analysis 已有能量 VAD 基建)切候选词边界,再按字符数摊 | 段级,段内边界糙 | 极小,纯树内 | 保底;精度天花板低 |
| **C. 外部工具**(stable-ts / MFA / aeneas) | 直接调 | 高 | 违反 in-tree-first 硬规则(AGENTS.md #1)+ 外部模型/依赖 | **否决**(`research/decisions/annotation-formats.md` 已有此口径) |
| **D. 独立对齐模型**(CTC/DTW + 文本嵌入) | 训练或引入 aligner | 未知 | 重,whisper 生态无现成轻量对齐器 | 否决 |

## 结论

1. **现状即答案的一半**:现有导出图拿不到 token 时间戳——「whisper 自带时间戳」
   是幻觉,whisper 本体不输出时间戳,whisperX 的时间戳也是从 cross-attention
   二次计算的。
2. **词级对齐只有路线 A 一条路**,且它的第一道门槛不在树内,在离线导出环境
   (本机缺 torch/transformers)。建议下个 sprint 先做**廉价原型验证**再决定
   是否投产,别直接改 asr 公共 API。
3. **路线 B 可以先行**:不动模型、不动 ABI,把预标注从「摊平」升级为
   「段内能量切分 + 字符摊分」,对 CC0 短语音的实用度已有明显收益。

## 下 sprint TASK 草案

- **TASK-A(原型,先做)**:`.scratch/align-proto/` 离线脚本(或临时 venv):
  用 HF transformers `output_attentions=True` 跑 whisper-tiny 对
  `samples/testdata/speech/` 的 CC0 短语音,导出 cross-attn,DP 切词边界,
  与人工标注的 2–3 个黄金区间对比,报**词边界平均绝对误差**。
  门槛:误差 ≤ 200 ms 才值得投产;> 500 ms 则放弃路线 A,转 B。
  产出:findings 追加到本文档 + 决策记录。
- **TASK-B(树内,视 A 结果)**:若 A 过门槛——重导出 decoder 带 attention
  输出入 `3rdparty/`(或模型包约定),`oa::asr` 增 `StatusOr<AlignedTranscript>
  align(const AudioBuffer&, ...)`,annotator `--align` 接线;若 A 不过——
  实现路线 B 的能量切分预标注。
- **无论 A/B**:预标注区间继续带 `meta["src"]` 溯源标注,对齐结果只进
  correction-aid 通道,不冒充人工标注(沿用 annotation-formats 决策口径)。

## 参考

- whisperX(Maria Attwood et al.)cross-attention + forced alignment 思路;
  其时间戳本质是注意力后处理,非模型原生输出。
- `research/decisions/dnn-real-models.md`:whisper-tiny 包选型与预处理对齐史。
- `research/decisions/annotation-formats.md`:stable-ts/MFA 否决先例。
## 决策追记(2026-12-13,SPRINT-13)

- **路线 B 已落地**(TASK-001,commit `14d956f`):annotator `--asr` 预标的内部词
  边界先按字符摊分,再吸附到 `oa::analysis::energyValleys` 的能量谷(半径 0.15 s,
  保序 + 末位钳制),真 whisper-tiny ONNX 构建跑通验证。
- **路线 A 原型(TASK-A)本 sprint 跳过**:用户决策「不装 torch,太重」。venv
  已建已删,环境零残留。TASK-A 的 200/500 ms 门槛与做法(见上文「下 sprint TASK
  草案」)原样保留,后续重启时可直接照跑;重启前提是明确接受离线装
  torch+transformers(~350MB)的成本。
- 结论不变:词级对齐只有路线 A 一条路;在 A 裁决之前,字符摊分 + 能量谷吸附
  是树内能做到的最好近似。

## 裁决追记(2026-12-13,SPRINT-16)

- **裁决:路线 A3 成立**——onnx-community/whisper-tiny_timestamped(资产
  SHA256 见 `research/decisions/dnn-real-models.md` SPRINT-16 节)的
  `decoder_with_past_model.onnx` 图**直接暴露 `cross_attentions.0..3`**
  (post-softmax,shape `[batch, 6 heads, dec_len, enc_len]`),无需图手术
  (A2)、无需 torch。触发条件即 30 分钟协议第 2 步的输出清单实查:留证
  `.scratch/align-proto/graph_outputs.txt`,encoder 1 / decoder_model 21 /
  decoder_with_past 13 个输出(基线包 1/17/17,delta 即 attention 信号;
  decoder_model 的 21 = logits + 16 present + 4 attention,with_past 的
  13 = logits + 8 decoder present + 4 attention——encoder KV 不进缓存,
  每步现算,图更干净)。
- 对齐信号取**第 2、3 层**(`cross_attentions.2` / `cross_attentions.3`):
  官方 alignment heads `[[2,2],[3,0],[3,2],[3,3],[3,4],[3,5]]` 全部落在
  这两层,asset 的 `generation_config.json` 已核对命中官方值。
- **无待请示项**:onnx 包(≈15MB,A2 分支)与 torch(A4b 分支)均未安装、
  无需安装——改选条件 1/2 未触发。
- 树内接线(SPRINT-17 候选 TASK-236)的输入条件就绪:`dnn::Session` 按名
  选输出现成(`modules/dnn/include/oa/dnn/dnn.hpp:47-50`),asr 逐步解码
  的 output_names 追加 `cross_attentions.2` / `cross_attentions.3` 两个
  名字即可(`modules/asr/src/asr.cpp:408-419`)。
- 待 TASK-235:零 torch 原型(numpy + onnxruntime)对 CC0 短语音实测词
  边界 MAE,按 200/500ms 门槛分档裁决(≤200ms 投产 / 200-500ms 不投产留
  结论 / >500ms 放弃转 B)。

## 原型实测与门槛裁决(2026-12-13,SPRINT-16 TASK-235)

- **实测**:零 torch 原型 `.scratch/align-proto/align_proto.py`(numpy +
  onnxruntime 1.23.2 user-site),管线:log-mel(slaney) → encoder → greedy
  decode(全序列重跑,逐步收 `cross_attentions.2/3` 末行) → 官方 6 个
  alignment heads → median_filter(7) → 逐头 z-score → 头间 mean → DTW
  切词,口径照 openai/whisper `timing.py:207-216`(post-softmax 变体)。
  黄金区间人工标注留证 `.scratch/align-proto/golden/`(2 条:short 全句
  11 词;long 前 5.9s 窗 13 词,均经逐词 wav 切片复核边界)。复跑入口
  `python3 .scratch/align-proto/align_proto.py`(无参驱动全量测量,汇总
  出 `mae_report.json`;退出码只反映测量完整性,不随 MAE 翻转)。
- **数字**(词起点 MAE):long-first **110.0 ms** / short **293.6 ms** /
  总体 **201.8 ms**。两条 whisper 转写与黄金逐词一致(词数、词序全对齐),
  测量完整 rc=0;逐词误差留档 `.scratch/align-proto/mae_report.json`。
- **裁决:总体 201.8ms 落 200–500ms 档 —— 不投产,结论留档**。距投产线
  仅 1.8ms,如实记录、不放宽门槛;SPRINT-17 候选(TASK-236 树内接线)按
  Sprint 冻结分支作废;route B(字符摊分 + 能量谷吸附,SPRINT-13 已落地)
  仍是树内唯一投产路径。
- **信号画像**(留档供复评):A3 通路信号真实有效,劣化点明确。连贯语速
  (long-first)110ms 已达实用档;词间停顿密集的 TTS 短句(short)劣化到
  294ms——中段词系统性偏早 170–690ms("recording"/"is"/"used"/"for"/
  "testing"),DTW 把停顿吞进词跨度,与 tiny 模型注意力在静音段摊薄一致,
  属模型容量限制而非管线缺陷(转写本身逐词全对)。若未来重启:第一试验
  是同管线换 whisper-base/small(只换模型目录与 alignment heads,资产与
  管线全复用),其次给 DTW 加停顿惩罚;树内接线成本结论(dnn 按名选输出
  + asr output_names 追加,见上文 TASK-234 节)不受本裁决影响,留档备用。
