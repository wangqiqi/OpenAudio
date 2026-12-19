# SPIKE-279 — whisper.cpp ggml 私有运行时作为 oa::dnn 第二 backend 的可行性(D3 决策依据)

> 调研人:高见远(tech-spiker)| 日期:2026-12-19
> 性质:悬置决策 ⚠️D3 的决策依据;源码/文档实证,未写业务代码
> 归档:主理人按 SPIKE 任务书落 research/spikes/(本文件)

**一句话结论先行**:张量级 `InferenceBackend` 与 ggml 全图私有运行时是**结构性失配**,不是工程细节问题;除非接口语义整体升级为 pipeline 级,否则 shim 出来的东西两头不讨好。量化收益应当走 **ORT 原生量化路线**拿下。此事不急,先看边界再动刀——边界看完了,刀不必动。

## 一、失配点逐条分析

接口基线(本地实证):`InferenceBackend` 四件套——`name() / load(model_path, SessionOptions) / run(vector<Tensor>, input_names, output_names) → vector<Tensor> / unload()`(`modules/dnn/include/oa/dnn/dnn.hpp:41-52`);`Tensor` 仅 Float32/Int64 两型(dnn.hpp:14-33);`SessionOptions` 仅 `intra_op_threads / use_gpu`(dnn.hpp:35-38);工厂注册 `"onnxruntime"` / `"null"`(dnn.hpp:74-77)。

**失配 1:run() 的无状态张量往返 vs whisper_state 状态机(核心失配)**
ORT 语义是"输入张量集→输出张量集",oa::asr 现在的用法正是如此:`encoder.run({mel})`(`modules/asr/src/asr.cpp` encode 调用)、`decoder.run({input_ids, encoder_hidden})`、KV-cache 路径把 `past_key_values.*` 张量显式进出。whisper.cpp 的 API 全不是这个形状:
- `whisper_full(ctx, params, const float* samples, int n_samples)`(whisper.h:607,注释明写 "Run the entire model: PCM -> log mel spectrogram -> encoder -> decoder -> text")——**吃原始 PCM,不吃张量**,输出是 `whisper_full_n_segments / whisper_full_get_segment_text`(whisper.h:634-660)的查询式 C API,`StatusOr<vector<Tensor>>` 装不下;
- 中层粒度存在:`whisper_set_mel`(whisper.h:297,可注入外部 mel,n_mel 必须 80)、`whisper_encode`(whisper.h:314)、`whisper_decode(tokens, n_tokens, n_past)`(whisper.h:331)、`whisper_get_logits`(whisper.h:419)——但 mel 缓存与 decoder KV cache 全部**藏在 whisper_state 内部**,`n_past` 是整数游标,past KV 无法像 ORT with-past 导出模型那样以张量形参注入导出。

**失配 2:asr 现有 KV-cache 解码路径无法映射**
`greedyDecodeKV` 依赖 with-past 模型的 `past_key_values.N.decoder.key` 等 17 个具名张量出入口。ggml 的 KV 在 state 里不暴露为张量,此路径对 ggml backend 只能整段重写或放弃——放弃即性能回退,重写即绕开接口。

**失配 3:输入语义污染(PCM vs 张量)**
若为迁就 `whisper_full` 而允许"输入张量 = 16kHz PCM",`InferenceBackend` 就不再是任务无关的张量抽象,而是一个"whisper-ASR 服务"——tts / generation / analysis 的复用假设即告失效。反过来,若只用 ggml 的 `whisper_encode/decode` 当张量 kernel,则失配 4 的代价又全额支付。

**失配 4:whisper.cpp 的核心附加值恰恰在张量接口之外**
它的真正卖点是 `whisper_full` 内部的 beam search、温度回退、entropy/logprob 阈值 fallback、DTW token 级时间戳(whisper.h:121-128,`dtw_token_timestamps` 在 :122,标注 **[EXPERIMENTAL]**)与内置 VAD。张量级 shim 只能拿到 encode/decode 两个裸 kernel,等于**付出全部集成成本却买不到这些**;而 oa::asr 已自持贪心解码 + 时间戳组装 + BPE(TASK-271),引入 shim 的结果是同一功能两份实现长期漂移。

**失配 5:模型/生命周期粒度**
`load` 单文件 → whisper ggml 单 bin 能对齐(`whisper_init_from_file_with_params`,whisper.h:210),但句柄是含词表+缓存的上下文而非纯会话;`SessionOptions` 对 flash_attn / gpu_device / DTW 开关(whisper.h:116-128)无处安放,扩公共 SessionOptions 又会波及 ORT backend 的选项语义。

**失配 6:模型双格式与 bundle 管线复杂化**
asr bundle 现为 `encoder_model.onnx + decoder_model.onnx (+ decoder_with_past_model.onnx) + vocab.json + MANIFEST 许可校验`。加 ggml 路线意味着同一模型两套量化产物、MANIFEST schema 扩展、SHA/审计双轨,CI(钉 ORT 1.26.0)之外再钉 whisper.cpp+ggml 版本——其 1.x 破坏性变更频繁,版本钉扎是持续性成本。

**须如实说明:哪些不是障碍**
- License:whisper.cpp 与 ggml 两仓库 LICENSE 均核实为 MIT("Copyright (c) 2023-2026 The ggml authors"),符合 AGENTS.md 硬规则 2。
- ABI 规则 3 可满足:ggml/whisper 头只进私有编译单元,与 `ort_backend.hpp` 现行模式一致。
- 3rdparty 可选 vendor 符合硬规则 1 的例外条款。
- 失配在**接口语义**,不在法律或工程结构——这是"能不能"与"值不值"的分界线。

**对任务书两处说法的核正**
- "Q5_0 量化"已核实:README:161-176 给出 `quantize ... q5_0` 完整用例;`GGML_TYPE_Q5_0 = 6`(ggml.h:225),量化格式版本 `GGML_QNT_VERSION 2`(ggml.h:46-47)。
- "mmap"**未核实,且证据相反**:whisper.cpp 核心加载器走 `std::ifstream` 回调,`whisper_model_load` 经 `loader->read` 整读入内存,未见 mmap;mmap 是 llama.cpp 的做法。决策若依赖"零拷贝加载"优势,该优势不成立。

## 二、三路线对比

| 维度 | A. 引入 ggml/whisper.cpp 为第二 backend | B. ORT 量化路线(保持单一 ONNX) | C. 维持现状(fp32 ORT + KV-cache) |
|------|------|------|------|
| **License** | MIT,合规(已核实两仓库) | ORT MIT,合规 | 无新增 |
| **接口适配** | **结构性失配**(失配 1-6):张量 shim 拿不到 beam search/fallback;PCM 进则污染抽象 | 零适配:`run()` 语义不变,量化产物照常 load | 零 |
| **工作量** | 高。backend shim 2-3 周只是开头;asr 双解码路径统一、bundle 双格式、CI 第二矩阵是长期账 | 低-中:量化脚本 + WER 回归门禁(约 1-2 周,主要是测试基建) | 零 |
| **性能预期** | CPU 强(NEON/AVX 深度手写)、Metal/CUDA/Vulkan 全平台(README:18-29),Q5_0 体积减半以上 | int4 weight-only(MatMulNBits)权重体积约 1/4,MatMul 有 CPU 加速 kernel;encoder 仅 2 个 conv 层,不量化损失有限 | 已有 KV-cache 优化,tiny/base 量级够用 |
| **质量风险** | ggml 量化成熟(WER 影响社区验证充分) | 有实证顾虑:社区通行做法是 whisper encoder 只量化 MatMul(默认含 Conv→ConvInteger 有质量/兼容问题);另有论文记录 dynamic int8 的 65ms 时间戳偏移回归案例。可控、可测 | 无 |
| **维护风险** | 高:上游 breaking changes 频繁,钉版双份;自持解码循环与 whisper_full 漂移 | 中:工具链官方,产物即普通 .onnx,CI 不动 | 无 |
| **与硬规则相容性** | 规则 2/3 可过;但若为泛化 ggml 而手写 graph 构建,撞规则 4"永不自研推理引擎" | 完全相容,强化"单一 ONNX 路线" | 完全相容 |
| **附加值兑现** | shim 路线基本不兑现(见失配 4);仅 asr 私有 pipeline 集成才兑现 | 兑现(体积/速度),以 WER 门禁保底 | — |

**折中方案盘点(任务书问的三条岔路)**
- **α "ggml 只用于 quantize、产物转 ONNX"**:不成立。ggml 块量化(Q5_0 等)在标准 ONNX op 集无对应;`MatMulInteger` 仅 u8/i8。转 ONNX 只能反量化回 fp16/fp32,体积与速度收益归零。量化通道是单向的:ONNX→ggml(官方转换路径)可行,反向无意义。
- **β "whisper.cpp 抽 decode 核心"**:decode 与 ggml 全图及 whisper_state 深度耦合,无可独立编译的 kernel 边界;抽出即 fork 自维护,成本最高,否。
- **γ 放弃 ggml、走 ORT 量化**:成立,且有三个子档:
  1. **int4 weight-only 块量化**(ORT 官方 `matmul_4bits_quantizer` → `MatMulNBits` 节点,block_size 128,RTN/HQQ/GPTQ 可选,作用于常权重 MatMul/Gather;`GatherBlockQuantized` 需 ORT ≥1.20):与 ggml Q5_0 最对标的 ORT 原生路线,Conv 不量化(whisper encoder 仅 2 个 conv,占比小);
  2. **MatMul-only dynamic int8**(`quantize_dynamic` 限 `op_types_to_quantize=['MatMul']`):零校准数据,社区在 whisper encoder 上的通行保守做法;
  3. static QDQ int8(需校准集):CPU 上 ORT 推荐 QDQ 表示,但对 whisper 的收益**未核实**(未找到 whisper 专项公开数据),暂不推荐。

## 三、推荐与改选条件

**推荐:路线 γ——ORT 原生量化,首选 int4 weight-only(MatMulNBits,MatMul+Gather),备选 MatMul-only dynamic int8;以 WER 回归测试为门禁。不引入 ggml backend。**

理由(老法子:假设一条,证伪一条):
1. 引入 ggml backend 的核心论据是"量化 + CPU 性能",而该收益 ORT 路线可拿到八成,且不动接口、不动 CI、不付双轨维护费;
2. 失配 1-4 表明张量 shim 是"付全款、收半货"——whisper.cpp 附加值(beam search/fallback/DTW/VAD)全部留在接口外;
3. 当前 asr 模型是 whisper-tiny 量级(kDecoderLayers=4,词表 51865),性能压力尚无实证;D3 是悬置决策而非燃眉需求。

**改选条件(什么情况换方案)——即 D3 的解除/重开判据:**
1. **产品形态要求零 ORT 依赖的小体积部署**(嵌入式/移动端,ORT 动态库体积不可接受)→ 重新开 A,但形态必须是 **asr 模块私有的 pipeline 后端**(绕开 dnn::Session,`Options.backend="whisper.cpp"`,ggml 头锁在 asr 私有编译单元),而非张量级 dnn backend——这是唯一把 whisper_full 附加值真正拿进来的路径;
2. **量化门禁失败**:int4/int8 变体在 `samples/testdata` 语料上 WER 绝对回归超阈值(建议 0.3%,SPIKE 实测定夺),且目标平台无 MatMulNBits 加速 → 重评 A;
3. **解码质量需求升级**:需要 beam search / fallback 级解码且自持循环无力追赶 → 同条件 1 的 asr 私有集成;
4. ggml/whisper.cpp 交付稳定版本化 ABI 且官方支持张量级子图调用 → 维护成本项重估。

**未核实项(决策前须补)**:MatMulNBits CPU kernel 对 ARM/非 VNNI x86 的加速矩阵;static QDQ 对 whisper 的 WER;ggml_parse_ftype 完整量化类型清单(k-quants 是否可用于 whisper quantize——只核实了 Q5_0 用例);本项目 asr 的基线 RTF/WER 数字(仓库内无 benchmark 产物)。

## 四、TASK 拆分建议

| TASK | 内容 | 产出/门禁 |
|------|------|-----------|
| **TASK-280a (SPIKE)** | whisper-tiny ONNX 的 int4 weight-only 与 MatMul-only dynamic int8 变体生成 + WER/RTF 基准(脚本与产物只进 `experiments/` 实验目录,不进主分支);对照 fp32 基线跑 `samples/testdata/speech` 夹具 | 假设-批跑-报告闭环;WER 回归 ≤0.3% 判过;结论登记实验目录 README |
| **TASK-281** | 过门禁后:asr 量化 bundle 支持——MANIFEST 增加 quantization 字段(`bundle.hpp/cpp` 扩展 + 单测),`Recognizer::create` 加载路径不变 | bundle schema 扩展,test_asr 增分支 |
| **TASK-282** | CI 冒烟:量化 bundle 在钉住的 ORT 1.26.0 上通过 test_dnn/test_asr | ctest 绿 |
| **TASK-283(可选)** | 本决策记录转入 `research/comparisons/`,作为 D3 关闭依据 | 文档 |

(注:主计划中 TASK-280 已被「词级时间戳能量谷吸附」占用,本表的量化 SPIKE 编号建议顺延,由规划师落表时定。)

## 参考

- [whisper.cpp include/whisper.h (master)](https://raw.githubusercontent.com/ggml-org/whisper.cpp/master/include/whisper.h)
- [whisper.cpp src/whisper.cpp (master)](https://raw.githubusercontent.com/ggml-org/whisper.cpp/master/src/whisper.cpp)
- [whisper.cpp README](https://github.com/ggml-org/whisper.cpp/blob/master/README.md)
- [whisper.cpp LICENSE](https://github.com/ggml-org/whisper.cpp/blob/master/LICENSE) · [ggml LICENSE](https://github.com/ggml-org/ggml/blob/master/LICENSE)
- [ggml include/ggml.h (master)](https://raw.githubusercontent.com/ggml-org/ggml/master/include/ggml.h)
- [whisper.cpp examples/quantize/quantize.cpp](https://github.com/ggml-org/whisper.cpp/blob/master/examples/quantize/quantize.cpp)
- [ORT Quantization docs](https://onnxruntime.ai/docs/performance/model-optimizations/quantization.html)
- [ORT quantization tools README](https://github.com/microsoft/onnxruntime/blob/main/onnxruntime/python/tools/quantization/README.md)
- [whisper-large-v3-turbo ONNX 模型卡(MatMul-only 动态量化实证)](https://huggingface.co/krivlin/whisper-large-v3-turbo-ivrit-ai-timestamped-onnx/blob/main/README.md)
- [Kokoro 蒸馏论文(dynamic-int8 ONNX 质量回归案例)](https://arxiv.org/html/2610.06817v1)
