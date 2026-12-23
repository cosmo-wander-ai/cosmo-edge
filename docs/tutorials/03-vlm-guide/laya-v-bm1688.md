---
title: 在 BM1688 上部署 Laya-V
description: 下载并导入模型和四个场景，用一张图片检查双区判断，再验证安全帽告警复核。
prev:
  text: VLM 与 DINO
  link: /tutorials/03-vlm-guide/vlm-guide
next:
  text: 算法编排
  link: /tutorials/04-pipeline-orchestration/pipeline-orchestration
---

# 在 BM1688 上部署 Laya-V

[魔搭 ModelScope（国内下载）](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge) · [Hugging Face](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/tree/3f9dfc72d74ece2afb8452e6abd39608e3384f35)

如果设备尚未安装 CosmoEdge，请先按[设备部署指南](../../guide/deployment.md)完成安装。已能登录设备的用户可以直接导入下方文件。

这份社区适配把 [Laya-V](https://huggingface.co/henilchopada/laya-v) 接入 CosmoEdge 模型仓库，直接在引擎内完成推理。它适合回答画面中能明确判断的问题，例如「作业区的人是否戴了安全帽」或「入口是否有人」。同一幅画面可以按区域提不同的问题。模型输出布尔或选项判断，开放式描述需要使用生成式模型。

## 先核对设备版本

本包面向 BM1688，模型编号为 `7200001`，版本为 `V1`。三个子模型都已移除内嵌固件，推理使用设备上已有的 BMRT。实测设备安装 libsophon 0.4.11，CosmoEdge 引擎实际加载的 `libbmrt.so.1.0` 来自 `f53a51db`，内置固件版本为 `f82bc96e`。请按性能报告（[魔搭](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/file/view/master/BENCHMARK_zh.md) · [Hugging Face](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/blob/3f9dfc72d74ece2afb8452e6abd39608e3384f35/BENCHMARK_zh.md)）中的文件摘要核对引擎实际加载的库。相同芯片或相同产品版本不能单独证明运行库一致。

如果运行库或固件不同，请使用本地转换指南（[魔搭](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/file/view/master/REBUILD_zh.md) · [Hugging Face](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/blob/3f9dfc72d74ece2afb8452e6abd39608e3384f35/REBUILD_zh.md)）和与目标设备匹配的工具链重新转换，先验证答案和时延，再启用现场任务。该模型包不提供 SDK、驱动、运行库或固件。

## 导入模型和场景

准备 BM1688 设备，确认引擎和前端均支持 [Laya-V 原生接入](https://github.com/cosmo-wander-ai/cosmo-edge/pull/219)，模型提供方可以选择 Laya-V。可参考 [CosmoEdge v1.2.0](https://github.com/cosmo-wander-ai/cosmo-edge/releases/tag/v1.2.0)。建议预留至少 4 GB 可用空间，用于暂存上传包和解压。已有同编号同版本模型请先备份。检查场景编号 97200011 至 97200014 是否已被占用，避免覆盖。

从同一行下载五个文件并放在同一目录。保留压缩包原样，校验通过后再导入。

| 下载来源 | 模型包（1.25 GB） | 四个场景 | 校验清单 | 许可与声明 |
|---|---|---|---|---|
| ModelScope | [下载模型](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/laya-v-bm1688-7200001-v1.tar.gz) | [下载场景](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/laya-scenes-bm1688-v1.tar.gz) | [SHA256SUMS](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/SHA256SUMS) | [LICENSE](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/LICENSE) · [NOTICE](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/NOTICE) |
| Hugging Face | [下载模型](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/laya-v-bm1688-7200001-v1.tar.gz?download=true) | [下载场景](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/laya-scenes-bm1688-v1.tar.gz?download=true) | [SHA256SUMS](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/SHA256SUMS?download=true) | [LICENSE](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/LICENSE?download=true) · [NOTICE](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/NOTICE?download=true) |

```sh
awk '$2=="laya-v-bm1688-7200001-v1.tar.gz" || $2=="laya-scenes-bm1688-v1.tar.gz" || $2=="LICENSE" || $2=="NOTICE"' SHA256SUMS | shasum -a 256 -c -
```

两个压缩包和两份许可文件都应显示 `OK`。若校验失败，请重新下载对应文件后再导入。

在 **模型仓库 → 导入模型** 选择模型包，导入后查找 **LayaVNative · 7200001 · V1**。在 **场景任务 → 导入任务** 选择场景包。导入会新增四个任务定义。通道、图片和区域需要自行配置。

## 用一张图片验证

1. 打开 **图片分析**，选择 `Laya Image ROI`，上传一张左半边有人的照片。把图片划为左右两个区域。左侧勾选安全帽和人员两个问题，右侧只选人员。首次加载出现 `configuration_preparing` 时，等约 30 秒再提交。
2. 检查左侧是否返回两项已完成的回答、右侧是否返回一项，再对照原图人工判断答案。推理完成只证明链路可用。

## 四个可导入场景

| 编号与名称 | 配置和用途 | 接口参数示例 |
|---|---|---|
| 97200014 · `Laya Image ROI` | 左区提问 `helmet` 和 `person`，右区只问 `person` | 图片双区 · [魔搭](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/image-analysis.json) · [HF](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/image-analysis.json) |
| 97200012 · `Laya Video ROI` | 区域与图片相同，每路每 10 秒采样一帧 | 视频双区 · [魔搭](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/multi-roi.json) · [HF](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/multi-roi.json) |
| 97200013 · `Laya River Debris` | 每 10 秒判断一次「河面是否有漂浮物」，默认整帧 | 河道漂浮物 · [魔搭](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/floating-object.json) · [HF](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/floating-object.json) |
| 97200011 · `Laya Helmet Review` | 检测器触发告警后复核，设备还需安装行人检测 1001003 和安全帽检测 2001036 | 安全帽复核 · [魔搭](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/helmet-review.json) · [HF](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/helmet-review.json) |

在网页上导入场景只需场景包。四份 JSON 用于调用接口时填写 `taskConfig` 字段。视频任务逐通道保存。图片接口创建任务时省略区域，在检测请求中传入完整配置。实测在创建和检测两个请求里重复传入相同区域会产生零尺寸裁剪。区域坐标为相对画面宽高的比值。问题由 ID 引用，修改问题含义时记得更新版本。

安全帽复核请将示例的 `params` 按键合入原检测任务，保留现场检测区域、时段和其余参数。进入通道参数，开启大模型审核，选择 `laya_v` 和 `7200001`，使用 `review` 模式，保持自动过滤关闭。通道配置可以覆盖场景默认开关。等检测器产生真实告警后，确认能用告警 ID 查回对应复核记录。

## 在设备上查看复核结果

进入 **事件中心 → 检测/分析 → 视觉复核记录 → 通用复核**，结合原图核对最近的判断结果。要查某条告警对应的记录，点击该行的 **复核**。涉及安全的告警请保留人工复核。

## 通过接口核验推理

登录后请求 `POST /gtw/cwai/event/LayaReviewPage`，传入 `format` 为 `typed-v1`，按 `requestId` 或 `eventId` 检索。检查返回行的 `response` 中 `execution` 为 `in_engine`、`atomic_code` 为 `7200001`，`manifest_sha256` 与下方清单摘要一致。复核和各问题的 `status` 均应为 `completed`。准备中、超时、不可用或无法判断的结果应单独记录，不能算作否定答案。

- 模型压缩包为 1,253,694,174 字节，展开后有 17 个模型资产及一份完整性清单。
- `native-assets.json` 的 SHA-256 为 `1efc802f891bb373a7d1e6026aa3962e7557ed573d0d4212289d9dae41375fae`。
- 固定配置为 `laya-256p-256s-v1`。BMRT 加载封装在 `model.nn` 中的子图，词嵌入和输出头等由 CPU 侧配合处理。无需另外启动 Python 推理服务。[查看 C++ 推理代码](https://github.com/cosmo-wander-ai/cosmo-edge/blob/main/src/nn/device/sophon/laya/laya_runner.cc)。
- 适用范围为 BM1688 版 CosmoEdge。压缩包不能直接交给 Transformers 或当作单个 BModel 使用。其他芯片需要另行转换和验证。

## 评估并发容量

先用单路确认问题和区域，再按每路 0.1 FPS 增加并发。请查看[性能测试报告](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/blob/3f9dfc72d74ece2afb8452e6abd39608e3384f35/BENCHMARK_zh.md)中的本包复测和历史压测，按实际区域数、问题数和常驻任务规划容量。现场准确率、真实视频流长稳和自动过滤需单独验收。

这是社区适配。模型来源、转换改动及组件许可见 [LICENSE](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/blob/3f9dfc72d74ece2afb8452e6abd39608e3384f35/LICENSE) 和 [NOTICE](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/blob/3f9dfc72d74ece2afb8452e6abd39608e3384f35/NOTICE)。[上游模型卡](https://huggingface.co/henilchopada/laya-v#data-and-licenses)披露了训练数据来源和教师标注方法。本仓库不分发训练样本、教师输出或监控素材。
