# SPIKE:libFuzzer 接入/升级对比(JSON/TextGrid/WAV 解析面)

**Date**: 2026-12-19
**Status**: Spike complete — 只读调研 + /tmp throwaway 实验(不入仓);结论:采纳
libFuzzer(引擎 clang-only + 语料回放保全双栈),30 秒实验即抓到一个**真实活缺陷**
(WAV fmt 负 sample_rate → `std::invalid_argument` 穿出 `decodeMemory`/`read`)
**Scope**: 零生产代码;本文档 + /tmp 实验产物 + 下 sprint TASK 草案。未触碰
ci.yml、ROADMAP.md、tests/(MSan job 由并行任务处理中)

---

## 问题

`docs/review-2026-12.md:141`:「JSON parser 无深度外的 fuzzer 目标(JSON/TextGrid/WAV
解析面)| tests/ | FB-3 之后再做;可接 libFuzzer 或简单随机喂」;`docs/review-2026-12.md:203`
把它列为待决策项 4(Fuzz 投入度)。FB-3 深度护栏已落地(`modules/annotation/src/formats/json.cpp:98`
`kMaxDepth = 256`,`json.cpp:130` 检查;见 `docs/review-2026-12.md:54`),review 提的
「之后」条件已满足。现状是 TASK-239 的固定种子随机喂护栏(`tests/unit/test_fuzz_parsers.cpp`),
问题:维持现状,还是接 libFuzzer?CI(gcc/MSVC/clang 三栈)怎么适配?

## 现状底账(复核)

- **契约**:`tests/unit/test_fuzz_parsers.cpp:1-10` — 畸形输入不崩、不挂(固定种子
  有界循环)、不越界抛(Status/StatusOr 报错);无框架手写 CHECK(`:29-35`)。
- **覆盖面**:四个入口同喂 — `load_json` / `load_textgrid` / `decodeMemory` /
  `read`(`test_fuzz_parsers.cpp:82-103`);合法变异基座由库自身 writer 生成
  (`:118-140`,`:251-257`)。
- **喂入策略**:3 个固定种子(`:267`);每种子纯随机 300 条、长度 0–512
  (`:188-198`);截断走 1..8 步进 + 倍增(`:202-213`);位翻转 300 条、每条 1–8 bit
  (`:215-229`,`flip_count(1,8)` 在 `:217`);JSON 深嵌套 1→100000(`:231-244`)。
- **注册**:`tests/CMakeLists.txt:63-66`(BUILD_oa_annotation AND BUILD_oa_audiocodecs
  门控),经 `oa_add_test` → `add_test`(`tests/CMakeLists.txt:21`)进 ctest。
- **战绩**:抓到过 TextGrid tokenizer 挂死(TASK-239 修复);JSON 深度护栏是
  FB-3 同 review 闭环的产物。
- **API 形态**:JSON/TextGrid 只有**文件路径**入口
  (`modules/annotation/include/oa/annotation/formats/json.hpp:37,43`;
  `textgrid.hpp:35,42`),无内存态 parse——fuzz target 每条输入需落盘临时文件。

## 实测事实(本机,只读;/tmp 实验)

1. **clang 侧就绪**:`clang 14.0.0-1ubuntu1.1`;libFuzzer 运行时**在位**——
   `/usr/lib/llvm-14/lib/clang/14.0.0/lib/linux/libclang_rt.fuzzer-x86_64.a` 及
   `fuzzer_no_main` 变体实测存在。
2. **gcc 侧无对应物**:本机 gcc/g++ 11.4.0;GCC 无 in-tree fuzzing engine
   (`-fsanitize=fuzzer` 是 clang 独有)。
3. **CI 三栈**:8 jobs(`ci.yml:13,52,79,110,152,191,235,259` = default/opencv/
   sanitize/thread-sanitize/onnxruntime/bench/macos/windows)。sanitize job 用默认
   gcc 链 ASan+UBSan(`ci.yml:95-98`);TSan job 是唯一显式 clang 的 job
   (`ci.yml:124-137`);windows job 不钉编译器 = **MSVC**(`ci.yml:259-284`)。
4. **/tmp throwaway 实验**(产物全在 /tmp,不入仓):core+annotation+audiocodecs
   共 12 个 TU 以 `clang++ -std=c++17 -fsanitize=address,undefined,fuzzer-no-link`
   **零告警编过**;唯一生成头依赖是 `oa/core/version.hpp`(`modules/core/include/oa/core/core.hpp:8`
   include,由 `version.hpp.in` 以 VERSION 1.8.1 渲染,`CMakeLists.txt:2`)。
   Target 源码只 include `oa/*` 头——AGENTS.md #3(公共头零第三方)无涉:libFuzzer
   运行时只链进测试可执行体,与 CI 已在链的 ASan/UBSan/TSan 运行时同类。
5. **30 秒 libFuzzer 短跑**(种子语料 = 手工最小合法 JSON/TextGrid/WAV):
   83565 次执行、27855 exec/s(含每输入落盘临时文件的开销)、新增覆盖单元 1746、
   peak RSS 383MB,**抓到一个 crash artifact(190 字节)**。
6. **活缺陷根因链**(crash artifact 复现定性,非 harness 伪阳性):
   - 触发 WAV 的 fmt `sample_rate = 0xFFFFE540`(uint32);`FmtChunk::sample_rate`
     是 `std::uint32_t`(`modules/audiocodecs/src/wav_io.cpp:32`),`static_cast<int>`
     后为 **-6848**(`wav_io.cpp:122`)。
   - `frame_layout` 只挡 `== 0`,不挡负值(`wav_io.cpp:125-127`);而
     `AudioFormat::valid()` 要求 `> 0`(`modules/core/include/oa/core/types.hpp:22`)。
   - 于是构造 `AudioBuffer(n_frames, af)`(`wav_io.cpp:194`;文件路径 `read`
     同走此路 `wav_io.cpp:264`)命中 `resize` 的抛出点
     (`modules/core/src/audio_buffer.cpp:14-15`)→ **`std::invalid_argument`
     穿出 `decodeMemory`(`wav_io.cpp:406`)与 `read`**,违反仓内自己的契约
     (`test_fuzz_parsers.cpp:3-6`)。
   - **C ABI 面有防御**:经 `oa_read_wav`(`modules/capi/src/oa_codecs.cpp:9,13`)
     时 `OA_CAPI_TRY_STAT` 兜住 `std::exception`/`...`
     (`modules/capi/src/capi_internal.hpp:85-97`)返回 unknown_error,不会 terminate。
   - 同类先例:FB-6 已修过姊妹缝隙(frames 超 int-max,`wav_io.cpp:138-141` 的
     注释明言「would throw past StatusOr/C ABI」)——同一失败类的另一根轴
     (sample_rate 负收窄)仍开着。
7. **单 bit 复现**(更能说明问题):合法 PCM16 WAV(sample_rate=8000)仅将
   sample_rate 最高字节置 MSB(0x00001F40 → 0x80001F40,int 侧即负)——实测
   `decodeMemory` 抛 `std::invalid_argument("AudioBuffer::resize invalid args")`;
   未修改基座 ok=1。**可由构造复现,不依赖 /tmp artifact 存活**。
8. **现状护栏为何没接住**:截断路径只取合法基座前缀(不改字段),纯随机路径需
   RIFF/WAVE magic + 一致 chunk walk(均匀字节下不可达);位翻转路径**在原理上
   差 1 个特定 bit**就能命中(基座 WAV 约 6752 bit 中的 1 bit,每次迭代 ≤8 翻转、
   900 次抽样,期望命中 ≈0.2)——三个固定种子恰好未中。实测:仓内原测试以
   clang+ASan+UBSan 于 /tmp 编译运行,**今日通过**(`test_fuzz_parsers OK`,
   exit=0)。即固定种子护栏距活缺陷一口气之遥,libFuzzer 30 秒踩到。

## 候选对比

| 候选 | 优点 | 缺点 | 风险 | 工作量 | CI 影响 | 适配度 |
|------|------|------|------|--------|---------|--------|
| **A. 维持现状固定种子随机喂** | 零新增;确定可复现;现成 ctest;已抓过真缺陷 | 变异空间封闭: magic 字节+字段一致性结构上不可达, 位翻转仅 8 bit/迭代; 覆盖无引导, 深路径(JSON v2 schema 分支、WAV 扩展 chunk、CTM/RTTM 文本面)进不去; 本次活缺陷实锤漏网 | 护栏给的是"确定性回归"不是"探索"; 新解析面要手工想变异策略 | 零 | 零 | 高(已是仓内风格), 但覆盖天花板实测已顶到 |
| **B. libFuzzer 引擎 + 语料回放驱动**(单推荐,见下) | 覆盖引导实测 30s/8.3 万次执行/27.8k exec/s 抓到活缺陷; -minimize_crash 一键最小化; artifact 直接转回归用例; 种子语料即文档 | 引擎 clang-only(GCC/MSVC 无对应物); 需管语料(入库种子+缓存增长语料); fuzz job 有时长成本; target 需防 OOM/慢单元(-max_len/-rss_limit/-timeout) | crash 即 CI 红——先修 TASK-A 再接 job, 否则第一天就红; 语料膨胀拖 runner(用 actions/cache + 周期 -merge 修剪) | M(拆 TASK 后实为 S+M 两步) | 安装步骤≈0(ubuntu-latest 自带 clang, TSan job 已 apt 装 clang `ci.yml:124-125`); 时盒 2–3 min/目标, build 仅 3 模块 ≪ sanitize job 的 9 模块; 语料入库小文件+SHA256SUMS; **双栈**: 引擎只跑 clang job, gcc/MSVC 走 plain-main 语料回放驱动进 BUILD_OA_TESTS+ctest——语料与历史 crash 回归全栈共享 | 高: 回放驱动就是无框架手写 CHECK 风格; BUILD_OA_FUZZ 门控默认 OFF 不扰默认构建; 公共头零依赖(实测 target 只 include oa/* 头); libFuzzer 是工具链运行时, 与已链的 sanitizer 运行时同类, 不违 in-tree-first(AGENTS.md #1) |

双栈兼容细节(候选 B 的关键设计):`LLVMFuzzerTestOneInput` 保持薄壳,真实喂入
逻辑放进可复用函数;同一份喂入函数接两个 main——libFuzzer main(clang,
`-fsanitize=fuzzer`)与 plain main(gcc/MSVC,回放 `corpus/` 目录 + 历史 crash
回归文件)。Windows CI(`ci.yml:259-284`)与默认 gcc job 因此**零改动**即获得
语料回归覆盖;引擎探索只在 clang job 发生。

## 推荐

**采纳候选 B:libFuzzer,分四步落地(TASK-A → D,见下)。** 理由:

1. **收益是实测量级的,不是推演**:现状护栏距一个真实契约违规只差 1 个特定 bit
   且固定种子未中(实测今日通过);libFuzzer 30 秒抓到同一缺陷。覆盖引导对
   「magic 字节 + 字段一致性」类结构的边际优势正是解析面 fuzzing 的教科书场景。
2. **成本可控**:引擎 clang-only 不碍事——clang 已是 runner 与 TSan job 的现有
   工具链;build 面(3 模块)远小于现有 sanitize job;运行时盒 2–3 分钟。
3. **双栈覆盖不缩水**:语料回放驱动让 gcc/MSVC 全栈吃到同一批语料与回归文件,
   引擎优势与仓规(AGENTS.md #1/#3、BUILD_OA_TESTS+ctest)零冲突。

**改选条件**(出现下列信号时换方案或降级):

1. **fuzz job 连续 2 个 sprint 无新发现且时常红在不稳定**(OOM/慢单元误报)——
   降级为 `on: schedule` nightly 或退回发布前手动跑,引擎与 target 保留。
2. **解析面不再是主要风险面**(如 capi 新表面成为外部输入主入口)——把 target
   面重定向到新入口,现有 target 转维护态。
3. **需要 GCC 侧插桩**(GCC 特有 UB/ABI 差异成为疑点)——换 AFL++(对 GCC 有
   插桩模式),回放驱动设计不变。
4. **MSan 并行任务收口后**若 LLVM 工具链策略统一到更高版本 clang(>14),无改选
   必要,仅重测 `-fsanitize=fuzzer` 兼容(14 已实测可用)。
5. **语料管理成本超预期**(入库语料 SHA256SUMS 频繁变更扰 review)——种子语料
   减到每 surface 1–3 个文件,增长语料只走 CI cache 不入库。

## TASK 拆分(下 sprint 草案)

- **TASK-A(S,先行,前置)**:修 `frame_layout` 负值缝隙——`wav_io.cpp:125-127`
  的 `== 0` 收紧为 `<= 0`(镜像 `valid()` 口径),`decodeMemory`(`:194`)与
  `read`(`:264`)两条路径同享;把 crash 形态固化为回归用例(单 bit MSB 变体可
  由构造重建,加 190B artifact 字节二选一或都加)进 `tests/unit/test_fuzz_parsers.cpp`
  或 `test_audiocodecs.cpp`。验收:新负测试以 Status 报错不抛;全测试绿。
  **不修此洞就接 fuzz job,CI 第一天即红。**
- **TASK-B(M)**:树内 fuzz targets——`tests/fuzz/` 下每 surface 一个
  `LLVMFuzzerTestOneInput`(JSON v2 / TextGrid / WAV decodeMemory+read;CTM/RTTM
  顺带,同在 `modules/annotation/src/formats/` 面);喂入函数与 plain-main 语料
  回放驱动共享,回放驱动以 `oa_add_test` 注册进 ctest(手写 CHECK 风格);
  新 CMake 选项 `BUILD_OA_FUZZ`(默认 OFF,非 clang 时配置期报错跳过);
  种子语料 `tests/fuzz/corpus/{json,textgrid,wav}/` 入库 + 沿
  `samples/testdata/SHA256SUMS` 惯例钉校验。验收:ctest 回放目标在默认构建
  (OFF)与 clang 构建(ON)都绿。
- **TASK-C(S)**:CI `fuzz` job——clang + `-fsanitize=address,undefined,fuzzer`,
  `-DOPENAUDIO_BUILD_LIST=core,annotation,audiocodecs -DBUILD_OA_FUZZ=ON`;
  先跑 ctest 回放,再每目标 `-max_total_time=120 -max_len=8192 -rss_limit_mb=2048
  -artifact_prefix=artifacts/`;crash artifact `upload-artifact`;增长语料
  `actions/cache` 周键缓存。预计 runner +3–5 分钟,晚于 TASK-A/B 合入。
- **TASK-D(S)**:政策落 `docs/`(一段即可):crash 处理流程
  (`-minimize_crash=1` → 字节进回归测试 → 修 → 语料 `-merge` 修剪)、
  语料入库口径、job 降级触发线(对应改选条件 1)。
- **可选 TASK-E(XS,非必需)**:`load_json`/`load_textgrid` 增内存态 parse 入口
  (现为路径 API,`json.hpp:43`/`textgrid.hpp:42`),target 免每输入落盘。
  实测 27.8k exec/s 已够用,仅在需要 10 倍吞吐时立。

## 参考

- `docs/review-2026-12.md:54`(FB-3)、`:141`(本 SPIKE 起源)、`:203`(决策项 4)。
- `tests/unit/test_fuzz_parsers.cpp`(TASK-239 现状护栏);
  `tests/CMakeLists.txt:63-66`(注册)。
- 活缺陷现场:`modules/audiocodecs/src/wav_io.cpp:32,122-127,138-141,194,264,406`;
  `modules/core/src/audio_buffer.cpp:14-15`;`modules/core/include/oa/core/types.hpp:22`;
  `modules/capi/src/capi_internal.hpp:85-97`;`modules/capi/src/oa_codecs.cpp:9,13`。
- 文风参照:`research/spikes/forced-alignment.md`。
- /tmp 实验产物(易失,不入仓;可按本文档第 5–8 条与 TASK-A 的可构造复现重造):
  `/tmp/spike-248-fuzz/`(target/驱动/种子语料/crash artifact
  `crash-d9cb0a69ce168f29f0219fd1dc4b70d71c76a96d`)。
