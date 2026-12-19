# SPIKE-277 — OpenAudio `tts` 的 G2P(文本→音素)前端选型(D1 悬置决策依据)

> 调研人:高见远(tech-spiker)| 日期:2026-12-19
> 性质:纯调研;license 原文逐一实证(GitHub API + LICENSE/词典源文件头 + GNU GPL FAQ + PyPI 元数据,全部当日实测);引文均为原文摘录
> 本地事实:`modules/tts/include/oa/tts/tts.hpp` 骨架已存在(当日 ls 实证);`dnn.hpp` Tensor 仅 Float32/Int64(`dnn.hpp:14`)

## 一、问题定义

`synthesize(text)` 要能工作,缺的是 text → phoneme-id 序列这一环。约束(AGENTS.md + 2026-12-19 owner 拍板):默认栈限 PD/MIT/MIT-0,BSD/Apache 只可进可选 `WITH_*`;公共头禁引第三方头;`capi` 纯 C;DNN 不自研推理引擎。D1 要在四条路线里裁决:**(a)** in-tree 词典+规则自建;**(b)** espeak-ng GPL 进程隔离;**(c)** 宽松协议现成前端 vendor/`WITH_*`;**(d)** 预音素化 bundle + 运行时 G2P-lite。

## 二、候选路线对比表

| 候选 | License | 语言覆盖 | 中文支持 | C++ 可移植性 | 维护活跃度 | 集成工作量 | 政策风险 |
|------|---------|----------|----------|--------------|------------|------------|----------|
| **(a) in-tree 词典+规则 G2P**(英文起步) | 全自建 + CMUdict(BSD-2 式,可入树) | 仅自建语言;英文可落地 | 自建成本极高(分词+多音字),宜后置 | **最佳**:纯 in-tree,零第三方依赖 | 自扛 | **高**(规范化+词典+LTS+多音字) | **低** |
| **(b) espeak-ng CLI 子进程** | espeak-ng GPL-3.0+(独立进程,不传染主库) | **100+ 语言,事实标准最强** | 有(普通话,自然度一般) | 中:fork/exec 跨平台可用,但用户须自装,不能进默认栈 | 活跃(12-15 推送,实测) | 中(进程管理+输出解析+平台探测+id 映射) | **中**:边界纪律依赖执行,分发形态受限 |
| **(c1) misaki vendor/移植** | **Apache-2.0**(GitHub API 实证,**非任务书所猜 MIT**) | en/ja/ko/zh/vi | 有(走 jieba 系) | **差**:Python-only,依赖 spaCy/neural G2P 模型,C++ 需重写 | 维护中 | 高(重写或引 Python 运行时,违背轻量原则) | 低(代码);其数据文件许可**未核实** |
| **(c2) Open JTalk** | **Modified BSD**(SourceForge 原文实证) | 仅日语 | 无 | **好**:C++ 原生,可入树/`WITH_*` | 缓慢但稳定 | 中 | 低 |
| **(c3) Python 前端库直接用** | phonemizer **GPL-3.0**(禁);g2pE Apache-2.0(重,需 DL 运行时);gruut MIT(Python-only) | 各异 | g2pM Apache-2.0(pypi 实证) | 差(Python-only) | 各异 | 中 | phonemizer 直接违反默认栈政策 |
| **(d) 预音素化 bundle + G2P-lite** | bundle 数据自带许可(逐 voice 声明);运行时代码全自建 | 跟随 bundle;覆盖=词表覆盖 | 可行(bundle 内嵌拼音/音素映射;pypinyin/jieba 均 MIT,可作离线工具链) | **最佳**:运行时纯 in-tree | 词表随 bundle 迭代 | **低-中**(与既定 "voice bundle phoneme-id 直入" 架构零摩擦) | 低(前提:遵守第六节红线) |

## 三、逐路线 license 实证与可核验 URL

**(a) 词典底座**
- CMUdict:BSD-2 式(CMU),"Copyright (C) 1993-2015 Carnegie Mellon University",允许带声明再分发——https://github.com/cmusphinx/cmudict/blob/master/LICENSE (原文已核)
- pypinyin:MIT(PyPI `info.license` 实证)——https://github.com/mozillazg/python-pinyin
- jieba:MIT(PyPI 实证)——https://github.com/fxsjy/jieba ;cn2an:MIT——https://github.com/Ailln/cn2an (GitHub API 实证)
- g2pM(kakaobrain):Apache-2.0(PyPI 实证)——https://github.com/kakaobrain/g2pM

**(b) espeak-ng**
- 程序:GPL-3.0+。README 原文:"eSpeak NG Text-to-Speech is released under the GPL version 3 or later license."——https://github.com/espeak-ng/espeak-ng/blob/master/README.md ;COPYING——https://github.com/espeak-ng/espeak-ng/blob/master/COPYING (GitHub API: spdx `gpl-3.0`)
- **数据:也是 GPL**(详见第六节红线,en_rules 文件头实证)——https://github.com/espeak-ng/espeak-ng/blob/master/dictsource/en_rules

**(c) 宽松前端候选**
- misaki:**Apache-2.0**(GitHub API 实证)——https://github.com/hexgrad/misaki ;README 原文:"To fallback to espeak: fallback = espeak.EspeakFallback(british=False)"、"Now outofdictionary words are handled by espeak."——即英文的 espeak 是**可选 OOV 回退**而非主路径,但引入 misaki[en] extras 即拖入 espeak-ng+phonemizer-fork;全部 API 为 Python。其词表数据(us_gold/us_silver)许可**未核实**。
- phonemizer(bootphon):**GPL-3.0**(GitHub API 实证)——https://github.com/bootphon/phonemizer → 排除出一切默认/可选栈。
- Open JTalk:**Modified BSD**——SourceForge 项目页原文:"This software is released under the Modified BSD license."——https://sourceforge.net/projects/open-jtalk/ ;Python 封装 pyopenjtalk 为 MIT——https://github.com/r9y9/pyopenjtalk (其 LICENSE.md 仅含 MIT 封装条款,Open JTalk 本体许可以上游 SourceForge 为准)。
- gruut:MIT(GitHub API 实证)——https://github.com/rhasspy/gruut ;g2pE:Apache-2.0——https://github.com/Kyubyong/g2p (API 实证)。

**(d) 预音素化 bundle 的工程先例**
- piper1-gpl:LICENSING.md 原文:"The Piper **engine** is GPL-3.0-or-later. That is a real license grant from this project, and it covers the code in this repository.";对 voice 模型不设统一许可,逐 voice MODEL_CARD 声明数据许可(如 `nl_BE-rdh-medium` CC0、`en_US-hifi_tts_92-medium` CC BY 4.0)——https://github.com/OHF-Voice/piper1-gpl (原文已核)
- ESPnet TTS 模型卡:HF `espnet/kan-bayashi_ljspeech_vits` YAML 原文 `license: cc-by-4.0`——https://huggingface.co/espnet/kan-bayashi_ljspeech_vits (模型卡是否用 espeak 音素化:**待核**,卡内未提)
- kokoro:Apache-2.0(2026-12-19 调研记录 API 实测)——https://github.com/hexgrad/kokoro

## 四、推荐与改选条件

**推荐:主路线 = (d) + (a) 合体**——voice bundle 自带「预音素化词典段(词→phoneme-id 序列)+ phoneme_id_map + 许可声明」,运行时只做 in-tree G2P-lite(文本规范化+查表+OOV 策略);espeak-ng CLI 作为**可选增强**保持外置进程(探测用户自装,默认关闭、不随库分发、不进 bundle);misaki/Open JTalk 等只作**离线工具链**生成词典数据,运行时不 vendor Python 代码。

理由:① 这是唯一一条让 `synthesize(text)` 在默认栈内零政策摩擦、且与既定 "bundle phoneme-id 直入" 架构零摩擦的路线;② piper 已证明"每 voice 自带许可声明 + 音素映射"的多模型生态可行;③ G2P-lite 的规范化部分(数字/标点)是低风险可自建的,恰好是把工作量压在刀刃上的拆法。

**改选条件**:① owner 若裁定"任意英文文本开箱即用、覆盖度优先于栈纯净度"→ (b) 升主路线(仍进程隔离);② misaki 若出现 C++ 实现且其词表许可核实干净 → 重评 (c1);③ 产品重心若落在日语 → Open JTalk(BSD)直接入树另立 TASK;④ 若同一库的多 voice 采用不同训练前端(espeak vs misaki),bundle 词典段 schema 必须带「前端类型+版本」字段,否则 id 空间漂移,此时 (d) 需回炉。

## 五、TASK 拆分建议(dnn/tts 切入点)

- **TASK-TTS-G2P-01**:`oa::tts` 定义 `G2p` 抽象与 `StatusOr<PhonemeSequence>`(与既有 `tts.hpp` 骨架合流);phoneme-id 序列入 `oa::dnn::Tensor`——注意现 Tensor 仅 Float32/Int64(`dnn.hpp:14`),Int32 类型需先裁决。
- **TASK-TTS-G2P-02**:in-tree G2P-lite 文本规范化(数字→词、序数、标点/空白切分、大小写),纯 C++,公共头零第三方包含。
- **TASK-TTS-G2P-03**:bundle 词典段 schema + MANIFEST 扩展(`lexicon`、`phoneme_id_map`、`license`、`frontend_version` 字段,学 piper MODEL_CARD);词典离线转换工具(外置脚本,产物进 bundle 不进主库源码)。
- **TASK-TTS-G2P-04**:OOV 策略:英文 LTS 规则 v0 + 明确 `Status` 拒绝路径;禁止静默降级(错误上下文进 `Status`)。
- **TASK-TTS-G2P-05**:可选 espeak-ng CLI 外置适配器(PATH 探测、子进程、`--ipa` 输出解析、超时/错误映射),默认关闭,文档写明第六节边界纪律。
- **TASK-TTS-G2P-06**:合规审计件:THIRD_PARTY 记录 + bundle 许可审计清单 + "由 espeak-ng X.Y 生成"来源标记规范。
- **TASK-TTS-G2P-07**:测试:`tests/unit`(规范化/词典/OOV 回归)+ espeak-ng 基线对拍(仅开发环境,基线数据不进主库)。

## 六、研发红线:espeak-ng 数据文件的协议口径(GPL 数据 vs GPL 代码)

1. **espeak-ng 的"数据"同样是 GPL。** 词典/规则源文件头部自带 GPL-3.0 声明——`dictsource/en_rules` 文件头原文:"Copyright (C) 2005 to 2014 by Jonathan Duddington ... Copyright (C) 2016-2017 Reece H. Dunn ... GNU General Public License ... either version 3 ... or (at your option) any later version."(原文已核);仓库级 COPYING 亦为 GPL-3.0。故编译产物 `espeak-ng-data`(phontab/phonindex/phondata、`*_dict`)是 GPL 程序的组成部分,README 中无任何针对数据目录的单独许可豁免(README 仅声明 GPL-3.0+ 与 getopt.c 的 BSD-2 例外,已核)。
2. **禁止项(数据侧红线)**:把 `espeak-ng-data` 文件或其衍生/裁剪/转码产物放进 OpenAudio 仓库、voice bundle、安装包或默认下载源。这与"不得链 `libespeak-ng`"是同一条红线的代码/数据两侧:FSF FAQ #IfLibraryIsGPL 原文:"the work as a whole must be licensed under the GPL";#GPLWrapper 原文:"No."——加一层 MIT/X11 wrapper 不改变组合作品性质。
3. **允许项(带纪律)**:以独立子进程运行用户自装的 espeak-ng。FSF 口径证据三件:#MereAggregation 原文:"pipes, sockets and command-line arguments are communication mechanisms normally used between two separate programs. So when they are used for communication, the modules normally are separate programs."(要求 arm's length,禁止交换复杂内部数据结构);#CanIUseGPLToolsForNF 原文:"the copyright on the editors and tools does not cover the code you write";#GPLOutput 原文:"when a program translates its input into some other form, the copyright status of the output inherits that of the input it was generated from."。即:GPL 工具音素化的输出**不被 GPL 传染**,继承输入文本的著作权状态。
4. **残余不确定性(必须写进 bundle 审计)**:espeak-ng 自身**没有** Bison 式的明示输出豁免条款;FSF 的例外警告(#CanIUseGPLToolsForNF)是"若输出大量复制程序内文本,复制部分按源许可"。IPA 音素序列属功能性、由输入派生,通常不构成"复制程序文本",但为稳妥:凡用 espeak-ng 生成的词典/音素数据进入 bundle,必须(a)标记生成工具与版本,(b)逐文件许可审计,(c)不得整段照搬 espeak 词典条目文本。"espeak-ng phonemized 数据(CC-BY-3.0)先例"本轮未定位到确切数据集本体——找到的可核近似先例为 ESPnet HF 模型卡 `license: cc-by-4.0`(原文已核,espeak 关联待核);此口径按"未完全核实"对待。
5. **引擎侧铁律(piper 案例,可引证机制)**:piper-phonemize README 原文:"This project (`piper-phonemize`) is no longer required, since **espeak-ng is now embedded into the Piper Python wheel directly**."——MIT 代码 + 直接内嵌 espeak-ng = 组合作品;继任 piper1-gpl 随即整体 GPL-3.0-or-later(LICENSING.md 原文引于第三节)。这就是"MIT piper 被 GPL 前端拖下水"的原文级证据链,OpenAudio 不许重演。
6. **三层边界速查**:运行 espeak-ng 子进程消费输出 = 可用(保持 arm's length);espeak 派生音素数据入 bundle = 灰区(按 FSF 口径可行 + 强制审计);espeak-ng-data 随包分发 = 禁止。

## 七、SPIKE 归档与待验证清单

- **归档建议**:本文件(research/spikes/tts-g2p.md,主理人已落);D1 裁决后由规划师把 TASK-TTS-G2P-01/02/03 排入 `tts` 模块首迭代,04-07 排第二迭代。
- **待验证**:① misaki 词表数据(us_gold/us_silver)许可;② ESPnet 模型卡与 espeak 音素化的关联出处;③ "espeak-ng phonemized CC-BY-3.0 先例"本体;④ pypinyin 音韵库(lu 系)内嵌拼音数据文件的子许可;⑤ `oa::dnn::Tensor` 增 Int32 的接口影响面(关联 `dnn.hpp:14`)。

## 参考来源

[espeak-ng README](https://github.com/espeak-ng/espeak-ng/blob/master/README.md) · [espeak-ng COPYING](https://github.com/espeak-ng/espeak-ng/blob/master/COPYING) · [dictsource/en_rules](https://github.com/espeak-ng/espeak-ng/blob/master/dictsource/en_rules) · [hexgrad/misaki](https://github.com/hexgrad/misaki) · [bootphon/phonemizer](https://github.com/bootphon/phonemizer) · [rhasspy/piper-phonemize](https://github.com/rhasspy/piper-phonemize) · [OHF-Voice/piper1-gpl LICENSING](https://github.com/OHF-Voice/piper1-gpl/blob/main/docs/LICENSING.md) · [Open JTalk (SourceForge)](https://sourceforge.net/projects/open-jtalk/) · [r9y9/pyopenjtalk](https://github.com/r9y9/pyopenjtalk) · [cmusphinx/cmudict LICENSE](https://github.com/cmusphinx/cmudict/blob/master/LICENSE) · [Kyubyong/g2p](https://github.com/Kyubyong/g2p) · [rhasspy/gruut](https://github.com/rhasspy/gruut) · [Ailln/cn2an](https://github.com/Ailln/cn2an) · [pypinyin (PyPI)](https://github.com/mozillazg/python-pinyin) · [jieba (PyPI)](https://github.com/fxsjy/jieba) · [kakaobrain/g2pM](https://github.com/kakaobrain/g2pM) · [espnet/kan-bayashi_ljspeech_vits (HF)](https://huggingface.co/espnet/kan-bayashi_ljspeech_vits) · [hexgrad/kokoro](https://github.com/hexgrad/kokoro) · [GNU GPL FAQ](https://www.gnu.org/licenses/gpl-faq.en.html)(#CanIUseGPLToolsForNF / #GPLOutput / #MereAggregation / #GPLWrapper / #IfLibraryIsGPL)
