---
title: CI 与质量检查
description: 面向开源协作的文档站、前端、C++ 后端、静态分析和平台发布构建检查入口。
prev:
  text: 后端开发
  link: /development/backend
next:
  text: 智能体辅助二次开发
  link: /development/agent-assisted-development
---

# CI 与质量检查

本文整理当前仓库中已经存在、可以逐步接入 CI 的质量检查入口。正式公开前，建议先把轻量检查放入 GitHub Actions，把依赖硬件或耗时较长的检查保留为手动工作流或 self-hosted runner。

## 推荐检查分层

| 层级 | 检查项 | 建议触发方式 |
| --- | --- | --- |
| 文档站 | `npm ci`、`npm run docs:verify` | 文档站输入变更的 PR / 手动 |
| 前端 | `npm ci`、`npm test`、`npm run build` | 前端输入变更的 PR / 手动 |
| C++ 格式 | clang-format 18 | 有新增或修改的 C++ 文件的 PR / 手动 |
| C++ 静态分析 | `scripts/static_analysis.sh --cppcheck` | 分析输入或工具变更的 PR / 手动 |
| CPU 测试构建 | `scripts/build_cpu_test.sh`、`build_cpu/cosmo-tests` | x86 构建或测试输入变更的 PR / 手动 |
| x86 Docker | [按宿主环境构建并启动](../guide/build.md#x86-docker-开发运行环境) | 手动 / release 前 |
| Sophon 发布包 | [选择 BM1688 / CV186X 和宿主入口](../guide/build.md#sophon-构建产物) | 手动 / self-hosted |
| Rockchip 发布包 | [选择 RK3576 / RV1126B](../guide/build.md#rockchip-构建产物) | 每日 02:12（北京时间）/ 手动 |

PR 从合并基点比较路径，覆盖删除和重命名的两端。混合改动执行各路径所需检查的并集。无法分类的路径仍触发 x86、文档、前端、ScenarioBench、离线精度和智能体六组检查。格式与静态分析按各自输入触发。

- 客户旅程工具及用例库、推送测试服务、VLM 评估工具、打包策略校验分别运行自己的测试。客户旅程还核对两份工作簿与生成的 JSON。缺少 Codex 的 Node 和 Artifact Tool 时，仅跳过两个 XLSX 导出用例。
- 变更 PR 路由脚本或两个 PR 相关工作流时运行全部套件和路由回归。仅修改格式脚本或路由测试时，只运行包含格式入口测试的路由回归。

- 仅修改现有 PR 模板或已列入 `scripts/pr-validation-scope.py` 的 Issue 表单及配置时，保留路由和结果汇总，跳过六组检查。新增模板仍按未知路径处理。
- 已识别的模型二进制文件和 RKNN 模型许可证不触发前端检查，仍按平台触发 agent 和适用的 x86 检查。资源模板、配置和翻译仍触发前端检查。
- Linux 的 agent 作业自动发现 `test/agent/test_*.py`。仅当触发 agent 的文件都属于 `tools/rknn/`、已列出的 RKNN 专属测试或上述 RKNN 产物时，才跳过 Windows 路由测试。共享入口、平台配置、远程访问和未知输入仍触发 Windows 测试。

`build-and-test` 在每个 PR 上报告结果。路由成功后，x86 构建通过或按范围跳过时，该检查通过。可手动运行 **PR Checks** 或 **Build and Test (x86)** 执行各自的全部检查。

## 文档站检查

根目录 `package.json` 用于 VitePress 文档站：

```bash
npm ci
npm run docs:verify
```

`docs:verify` 依次执行：

1. `gitee:readme:check`：检查 Gitee README 与源文件是否同步。
2. `check-model-porting.mjs` 核对中英文模型适配教程是否覆盖芯片名称和产物格式。该检查只影响文档验证。
3. `docs:build`：构建完整 VitePress 文档站、检查站内链接，并生成基准报告页面。
4. `benchmarks:v1.1:validate -- --output-root docs/.vitepress/dist/benchmarks/scenario-bench/v1.1`：直接验证基准源码和本次构建报告的证据、校验和、公开数据边界及包内链接。

本地预览：

```bash
npm run docs:preview
```

说明：

- 文档站输入包括 README 同步文件、基准报告生成脚本和历史基准数据。单独修改 ScenarioBench 工具时运行工具测试，无需刷新历史发布清单。
- `docs:verify` 保留清单摘要格式和报告包校验和检查。发布基准或更新工具快照时，运行 `npm run benchmarks:v1.1:validate -- --check-current-tool`，额外比对当前工具文件与发布清单中的 SHA-256。
- 教程由 VitePress 编译并检查站内链接；不再通过专项脚本约束固定页面的标题、H1、
  导航、图片 alt 或 frontmatter 渲染形态。
- 基准完整验证已经覆盖源码，因此不在构建前重复执行 `--source-only`；该参数仍可用于
  单独检查基准源码。
- 基准验证保留报告完整性、数据投影、证据限制、校验和与包内链接检查；不再锁定
  CSS 类名和数量、标题或说明的具体措辞。
- 不再专项扫描 README 和其他文档中的官网报告 URL，也不将这些绝对 URL 映射到本地
  构建目录检查目标是否存在；报告清单和包内相对链接继续验证。
- 当前依赖审计可能报告 npm dependency vulnerabilities，公开发布前应单独评估并记录处理结论。

## 前端检查

前端工程位于 `src/web`，并包含独立的 `package-lock.json`：

```bash
cd src/web
npm ci
npm test
npm run build
npm run resource-i18n:check
```

说明：

- `npm test` 使用 Node 原生测试运行器串行执行显式列出的测试入口，覆盖 API、
  请求、参数、流程及组件行为；前端 CI 在构建前执行它。单项测试可直接运行
  `node --experimental-vm-modules --test scripts/<测试文件>.mjs`。
- `npm run build` 的 `prebuild` 只执行 `i18n:check`，不再隐式运行行为测试。
- `i18n:check` 直接检查双语键一致性、短译键及源码使用的翻译键。
  术语文档用于人工维护，不再强制其表格与运行时配置同步。
- 弹窗按钮措辞不再由独立正则校验强制限制；组件行为和浏览器布局检查继续保留，
  可选工作流不再生成源码或 CSS 变体来验证这些检查本身。
- `resource-i18n:check` 用于检查资源类国际化内容是否同步。
- 如果修改了资源文本，可先运行 `npm run resource-i18n:sync`，再复查 diff。

## C++ 格式检查

仓库提供 `scripts/format_check.sh`：

```bash
bash scripts/format_check.sh --check
```

仅检查暂存区文件：

```bash
bash scripts/format_check.sh --staged --check
```

自动格式化：

```bash
bash scripts/format_check.sh --fix
```

说明：

- 手动全量检查覆盖 `src` 与 `test` 下的 `.h` 和 `.cc` 文件，排除构建目录。
- 提交钩子用 `--staged` 选取暂存文件。PR 用 `bash scripts/format_check.sh --base-ref REF --check` 检查合并基点 REF 到 HEAD 新增或修改的文件。两种模式互斥，均排除删除项和 `3rd`、`prebuild`、`node_modules` 目录。
- 需要 clang-format 18。Git 查询失败时检查失败，成功查询但没有符合条件的文件时直接通过。

## C++ 静态分析

仓库提供 `scripts/static_analysis.sh`：

```bash
bash scripts/static_analysis.sh --cppcheck
bash scripts/static_analysis.sh --clang-tidy
bash scripts/static_analysis.sh --all
```

说明：

- hook、CI 和手动 cppcheck 检查统一通过此脚本执行。`--profile full`（默认）启用 warning、style、performance、portability。`--profile commit` 启用 warning。两者均包含默认的 error 检查。
- `full` 使用 Python 3 核验自研头文件的 `unusedStructMember`。只有 Cppcheck 的符号数据确证同一字段在项目代码中有引用时，才将候选判为已使用。其余启用的诊断和工具错误均使检查失败。将 `COSMO_CPPCHECK_REPORT_DIR` 设为已有私有目录可保存原始 XML、退出状态及字段引用证据。
- `--staged` 检查暂存的 `.h` / `.cc` 文件；`--base-ref REF` 检查 REF 与 HEAD 之间 `src` / `test` 下的变更文件，两者互斥。CI 计算 merge-base 后传入 `--base-ref`，删除文件不参与检查。
- 直接运行 `--cppcheck` 时缺少工具会失败；hook 和 `--all` 会跳过未安装的工具，`--all` 汇总已执行检查的失败。
- `clang-tidy` 依赖 `build/compile_commands.json`，需要先完成对应构建配置。
- `--summary` 可从 `build.log` 中汇总常见编译告警。

## CPU 测试构建

按[构建指南的 CPU 测试路径](../guide/build.md#cpu-测试构建)，在 Linux x86_64 宿主机
使用仓库构建容器，先构建 `build_cpu/cosmo-tests`，再单独执行测试并检查结果。
该入口使用 CPU 后端和 ONNX Runtime，并生成或链接 `compile_commands.json`。
生成二进制不代表测试已通过；构建镜像和运行库路径在构建指南统一维护。

## x86 Docker 验证

x86 开发模式可用于集成级验证：

- **Linux**:
  ```bash
  ./scripts/docker-compose.sh -f docker-compose.x86.yml up -d --build
  ./scripts/docker-compose.sh -f docker-compose.x86.yml logs -f
  ./scripts/docker-compose.sh -f docker-compose.x86.yml down
  ```
- **Windows (PowerShell/CMD)**:
  ```powershell
  docker compose -f docker-compose.x86.windows.yml up -d --build
  docker compose -f docker-compose.x86.windows.yml logs -f
  docker compose -f docker-compose.x86.windows.yml down
  ```

建议在 release 前至少确认：

- Web 控制台可以访问。
- 核心服务进程正常启动。
- 常用端口没有冲突。
- 首次体验路径没有阻塞。

## Sophon 发布包验证

按[构建指南](../guide/build.md#sophon-构建产物)选择 BM1688 / CV186X 和宿主环境。
每个 `build_output/<profile>/<chip>/` 目录应包含唯一安装包、`TARGET_CHIP` 和 `SHA256SUMS`。
构建会生成 aarch64 测试程序，但其执行需要匹配的设备与运行库；包审计不替代设备验收。

## Rockchip 交叉编译矩阵

`.github/workflows/ci-build-rockchip.yml` 使用共享 Rockchip Compose 入口，对
RK3576 和 RV1126B 分别运行矩阵任务。它会在手动触发及每日北京时间 02:12
（UTC 前一日 18:12）运行。定时工作流只有进入 GitHub 默认分支后才会生效。

本地构建按[Rockchip 构建指南](../guide/build.md#rockchip-构建产物)选择一个目标芯片，
在 Linux x86_64 宿主机的 Bash 中执行，再核对该目标的包与校验和。

进入芯片矩阵前，工作流统一执行一次脚本语法、运行路径、迁移升级、打包策略和媒体依赖锁定检查。通过后分别执行以下检查：

1. 从 `Dockerfile.rockchip` 构建同一个锁定镜像，并验证共享 Compose 配置。
2. 从干净的 `build_rknn/` 为两个芯片分别交叉编译、构建测试程序和打包。
3. 要求 `build_output/<chip>/` 中只存在一个普通文件类型的包，并校验目标标记、
   媒体 profile 与 SHA-256。
4. 确认 `cosmo-tests`、`cosmo-rknn-backend-smoke` 和
   `cosmo-rknn-fastpath-qualify` 都是 ARM aarch64 程序。
5. RK3576 包必须包含 RKLLM 运行库与许可证；RV1126B 包必须不包含它们。
6. 上传每个芯片的包、身份文件、校验和及三个验证程序，保留 7 天。

RV1126B 矩阵使用 `COSMO_PACKAGE_MODELS=include`，从已归档的 AGPL-3.0 社区示例
artifact manifest 生成 overlay，并校验两个模型、bundle 清单和许可证是否随包交付。
该矩阵只证明公开示例包可构建，不把示例模型描述为商业交付或自研模型。商业/专有模型仍需
使用独立清单，在已授权环境中构建并上板验证。
普通构建任务只有 `contents: read`；仅手动发布任务获得
`packages: write`，将通过矩阵的共享镜像推送到 GHCR。同一分支的重叠运行会取消旧任务。
GitHub 托管的 x86 runner 只交叉编译和审计，不执行 aarch64 程序。
