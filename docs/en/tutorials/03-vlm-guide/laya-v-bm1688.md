---
title: Deploy Laya-V on BM1688
description: Import the model and four scenes, check two regions on a single image and verify a helmet alert.
prev:
  text: VLM and DINO
  link: /en/tutorials/03-vlm-guide/vlm-guide
next:
  text: Pipeline Orchestration
  link: /en/tutorials/04-pipeline-orchestration/pipeline-orchestration
---

# Deploy Laya-V on BM1688

[ModelScope](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge) · [Hugging Face](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/tree/3f9dfc72d74ece2afb8452e6abd39608e3384f35)

If your device needs CosmoEdge, follow the [device deployment guide](../../guide/deployment.md) first. If you can already sign in, start with the files below.

This community build runs [Laya-V](https://huggingface.co/henilchopada/laya-v) inside the CosmoEdge engine on a Sophon BM1688. Ask a focused question about a frame, a region of interest (ROI) or a detector alert. For example, ask about a helmet in the work zone and check only for people at the entrance. The model supports structured yes/no and choice judgments. Use a generative model for open-ended captions.

## Check your device first

This build targets BM1688, model `7200001`, version `V1`. All three graphs use the firmware supplied by the installed BMRT. The test device had libsophon 0.4.11. Its CosmoEdge engine loaded `libbmrt.so.1.0` from revision `f53a51db` with built-in firmware `f82bc96e`. Check the loaded library against the digest in the benchmark report ([Hugging Face](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/blob/3f9dfc72d74ece2afb8452e6abd39608e3384f35/BENCHMARK.md) · [ModelScope](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/file/view/master/BENCHMARK.md)). Devices with the same chip or application version may load different libraries.

For a different runtime or firmware, follow the local build guide ([Hugging Face](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/blob/3f9dfc72d74ece2afb8452e6abd39608e3384f35/REBUILD.md) · [ModelScope](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/file/view/master/REBUILD.md)) with a matching toolchain. Check answers and latency before enabling live tasks. The download contains no SDK, drivers, runtime libraries or firmware.

## Install the model and scenes

Use a BM1688 with the [CosmoEdge native Laya integration](https://github.com/cosmo-wander-ai/cosmo-edge/pull/219) and matching web UI. The [v1.2.0 release](https://github.com/cosmo-wander-ai/cosmo-edge/releases/tag/v1.2.0) is a reference. Check that the provider list includes Laya-V. Keep at least 4 GB free on the device for staging and extraction. Back up any existing model with the same code and version. Check for existing scene IDs 97200011–97200014 before importing.

Choose one source and save all five files in one directory. Keep both archives intact and verify the files before importing.

| Source | Model (1.25 GB) | Four scenes | Checksums | License and notices |
|---|---|---|---|---|
| Hugging Face | [Download model](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/laya-v-bm1688-7200001-v1.tar.gz?download=true) | [Download scenes](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/laya-scenes-bm1688-v1.tar.gz?download=true) | [SHA256SUMS](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/SHA256SUMS?download=true) | [LICENSE](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/LICENSE?download=true) · [NOTICE](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/NOTICE?download=true) |
| ModelScope | [Download model](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/laya-v-bm1688-7200001-v1.tar.gz) | [Download scenes](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/laya-scenes-bm1688-v1.tar.gz) | [SHA256SUMS](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/SHA256SUMS) | [LICENSE](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/LICENSE) · [NOTICE](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/NOTICE) |

```sh
awk '$2=="laya-v-bm1688-7200001-v1.tar.gz" || $2=="laya-scenes-bm1688-v1.tar.gz" || $2=="LICENSE" || $2=="NOTICE"' SHA256SUMS | shasum -a 256 -c -
```

Both archives and both license files should return `OK`. If a check fails, download that file again before importing.

In **Model Repository → Import Model**, select only the model archive. Check for **LayaVNative · 7200001 · V1**. In **Scene Tasks → Import Task**, select only the scene archive. This installs four definitions. Supply your own input and regions.

## Try one image

1. Open **Image Analysis** and select `Laya Image ROI`. Use a photo with a person in the left half. Draw the two halves and assign the questions in the table. Submit the image. Allow time for the first configuration to load. If the response says `configuration_preparing`, retry after about 30 seconds.
2. Check for two completed judgments, with two answers on the left and one on the right. Compare the answers to the image yourself. A completed request only confirms execution.

## Four examples

| ID and scene | Input and question selection | API example |
|---|---|---|
| 97200014 · `Laya Image ROI` | Left asks `helmet` and `person`. Right asks `person`. | image-analysis.json · [HF](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/image-analysis.json) · [ModelScope](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/image-analysis.json) |
| 97200012 · `Laya Video ROI` | Same two regions, sampled at 0.1 FPS. | multi-roi.json · [HF](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/multi-roi.json) · [ModelScope](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/multi-roi.json) |
| 97200013 · `Laya River Debris` | Full frame every 10 s. The prompt asks in Chinese whether there is floating debris on a river. | floating-object.json · [HF](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/floating-object.json) · [ModelScope](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/floating-object.json) |
| 97200011 · `Laya Helmet Review` | Review detector alerts. Requires separate pedestrian and helmet models 1001003 and 2001036. | helmet-review.json · [HF](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/resolve/3f9dfc72d74ece2afb8452e6abd39608e3384f35/helmet-review.json) · [ModelScope](https://modelscope.cn/models/samuelseu/Laya-V-BM1688-CosmoEdge/resolve/28058dcf6a1955de496b09cca3830ca071f24000/helmet-review.json) |

The JSON files are examples for the `taskConfig` field. Import the scene archive in the web interface. Use the JSON files when calling the API. For video, configure and save one channel at a time. In the picture API, create the task without areas and send the full configuration at detection time. Sending identical areas at creation and detection produced zero-size crops on the tested build. Coordinates are normalized to the frame. Keep each question ID stable and increment its version when the meaning changes.

For helmet review, merge the example parameters by key into the existing detector task and retain its geometry, schedule and unrelated settings. In channel settings, enable large-model review and select `laya_v` and `7200001`. Channel overrides can enable review while the scene's default toggle is off. Use review mode and leave automatic filtering disabled. Check that an actual detector event links to its review. Check the reverse lookup using the event ID.

## Check a review in CosmoEdge

Open **Event Center → Detection / Analysis → Visual review records → General reviews**. Compare a recent result with the source image. To see the reviews for a specific alert, click **Review** on its row. Have a person check safety decisions.

## Verify execution through the API

Use the authenticated `POST /gtw/cwai/event/LayaReviewPage` route with `format` set to `typed-v1` and the relevant `requestId` or `eventId`. Inspect `response.execution` = `in_engine`, `atomic_code` = `7200001`, `manifest_sha256` matching the digest below and `status` = `completed` on the response and each question item. Keep unavailable, timed-out, preparing or unknown results separate from negative answers.

- Archive size is 1,253,694,174 bytes. The archive contains 17 model assets plus an integrity manifest.
- The expected SHA-256 of `native-assets.json` is `1efc802f891bb373a7d1e6026aa3962e7557ed573d0d4212289d9dae41375fae`.
- The fixed profile is `laya-256p-256s-v1`. BMRT runs compiled graphs packaged in `model.nn`. CPU-side assets include embeddings and output heads. No Python worker is required. See the [C++ runner](https://github.com/cosmo-wander-ai/cosmo-edge/blob/main/src/nn/device/sophon/laya/laya_runner.cc).
- Load this BM1688 package through CosmoEdge. Transformers and standalone BModel loaders cannot open the archive directly. Other hardware needs its own build and validation.

## Plan capacity

Start with one channel to check the questions and regions. Increase load at 0.1 FPS per channel. The [performance report](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/blob/3f9dfc72d74ece2afb8452e6abd39608e3384f35/BENCHMARK.md) separates the retest of this package from historical capacity results. Plan for the number of regions and questions and for other workloads on your device. Validate field accuracy, sustained live streams and automated suppression separately.

This is a community conversion. See [LICENSE](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/blob/3f9dfc72d74ece2afb8452e6abd39608e3384f35/LICENSE) and [NOTICE](https://huggingface.co/SamuelHus/Laya-V-BM1688-CosmoEdge/blob/3f9dfc72d74ece2afb8452e6abd39608e3384f35/NOTICE) for provenance, modifications and component terms. The [upstream model card](https://huggingface.co/henilchopada/laya-v#data-and-licenses) describes training sources and teacher labels. No training samples, teacher outputs or surveillance footage are included here.
