---
title: 运行配置
description: 当前 Compose、运行脚本和 CMake 中可确认的环境变量、目录、端口及构建选项。
prev:
  text: 部署指南
  link: /guide/deployment
next:
  text: 故障排查
  link: /guide/troubleshooting
---

# 运行配置

本文只记录当前仓库可以从 Docker Compose、Dockerfile、CMake 和启动脚本确认的配置。
平台构建入口和完整命令见[构建指南](./build.md)，安装与升级见[部署指南](./deployment.md)。

## Docker Compose 入口

| 用途 | 文件 / 入口 | 服务 |
| --- | --- | --- |
| x86 Linux | `docker-compose.x86.yml` | `cosmo-x86` |
| x86 Windows | `docker-compose.x86.windows.yml` | `cosmo-x86` |
| Apple Silicon macOS Preview | `scripts/macos-docker-preview.sh` → `docker-compose.x86.macos.yml` | `cosmo-x86-macos` |
| Sophon 发布包 | `docker-compose.sophon.yml` | `cosmo-sophon-package` |
| Rockchip 发布包 | `docker-compose.rockchip.yml` | `cosmo-rockchip-package` |

优先使用 `scripts/docker-compose.sh` 调用一次性构建服务；它会选择当前可用的 Compose V2/V1。

## x86 Docker 配置

`Dockerfile.x86` 的主要构建参数：

| 参数 | 默认值 | 说明 |
| --- | --- | --- |
| `RESOURCE_DIR` | `data/resource/aiboxresource_x86` | 安装到运行镜像的资源目录 |
| `COSMO_BUILD_JOBS` | 未设置时由构建脚本使用 `nproc` | CPU 构建并行度；Mac Preview 默认覆盖为 `1` |

运行镜像设置：

| 变量 | 默认值 | 说明 |
| --- | --- | --- |
| `INSTALLPATH` | `/appfs/cosmo_wander/cwai_data` | 主安装目录 |
| `COSMO_PLATFORM_TYPE` | `x86_64` | 运行平台类型 |

Windows 和 macOS Preview 支持以下宿主机覆盖：

| 变量 | 默认值 | 说明 |
| --- | --- | --- |
| `COSMO_X86_WEB_PORT` | `8080` | Web 主机端口；Mac 仍只绑定 `127.0.0.1` |
| `COSMO_X86_BUILD_JOBS` | `1`（仅 Mac Preview） | amd64 仿真构建并行度 |

`scripts/docker-entrypoint.x86.sh` 创建数据和日志目录后执行：

```bash
${INSTALLPATH}/scripts/run_start.sh start /data/cwaiuserdata/log/logs/INTE_RUN_container.log
```

## 管理平台签名凭据

向管理平台发送签名请求时，运行环境必须同时配置以下变量；变量值是凭据文件的绝对路径：

| 变量 | 说明 |
| --- | --- |
| `COSMO_APP_KEY_FILE` | App Key 文件 |
| `COSMO_APP_SECRET_FILE` | App Secret 文件 |

两个文件都必须是普通文件，大小不超过 4096 字节，并且只包含一行非空内容。建议以只读
方式挂载并限制权限，不要把实际凭据写入镜像、Compose 文件或仓库。两个变量均未设置时，
签名管理平台请求保持禁用；只配置一个变量、使用相对路径或无效文件时，请求会被拒绝。

## Sophon 构建配置

芯片型号通过 Compose 服务后的 `--chip <型号>` 传入：

| 参数 | 支持值 | 默认值 |
| --- | --- | --- |
| `--chip` | `bm1688`、`cv186x` | `bm1688` |

`docker-compose.sophon.yml` 向构建容器传入：

| 变量 | 默认值 | 说明 |
| --- | --- | --- |
| `COSMO_MODEL_GUARD_BUILD_PROFILE` | `public-runtime` | `public-runtime`（Open）或 `production-release`（Protected） |
| `COSMO_PACKAGE_MODELS` | `include` | `include` 或 `preserve`；公开可部署包使用 `include` |
| `NPM_CONFIG_MAXSOCKETS` | `1` | npm 最大并发连接数 |
| `NPM_CONFIG_PROGRESS` | `false` | 关闭 npm 进度输出 |
| `NPM_CONFIG_FETCH_RETRIES` | `3` | npm 拉取重试次数 |
| `NPM_CONFIG_FETCH_TIMEOUT` | `120000` | npm 拉取超时，单位毫秒 |
| `NPM_CONFIG_PREFER_OFFLINE` | `true` | 优先使用 Compose npm 缓存 |
| `NPM_CONFIG_UPDATE_NOTIFIER` | `false` | 关闭 npm 更新提示 |

该 Compose 服务直接使用预构建 GHCR 镜像，不再提供旧文档中的 apt、Node 或 Rustup
镜像下载变量。网络排查应关注 GHCR 镜像拉取、npm 缓存填充和当前构建日志。

## Rockchip 构建配置

| 变量 / 参数 | 默认值 | 说明 |
| --- | --- | --- |
| `COSMO_TARGET_CHIP` | `rk3576` | `rk3576`、`rk3588` 或 `rv1126b`，由 Compose 传给 `--chip` |
| `COSMO_MODEL_GUARD_BUILD_PROFILE` | `public-runtime` | Open，RK3576 和 RK3588 可选 `production-release` |
| `COSMO_MODEL_GUARD_SDK_ROOT` | `prebuild/model-guard-v2.6.0-rknn-abi1/` | Model Guard v2.6.0 RKNN SDK，覆盖路径须在容器内可访问 |
| `COSMO_MODEL_GUARD_SDK_CHECKSUM_FILE` | SDK 根目录的 `sdk-files.sha256` | v2.6.0 SDK 的配套校验清单 |
| `COSMO_MODEL_GUARD_SDK_CHECKSUM_SHA256` | 源码固定的清单 SHA-256 | 显式使用另一份获准 SDK 时提供其清单的已核准 SHA-256 |
| `COSMO_PACKAGE_MODELS` | `include` | `include` 携带模型；`preserve` 保留设备已有模型，不用于空白设备初始化 |
| `COSMO_BUILD_JOBS` | `4` | 交叉构建并行度 |
| `COSMO_ROCKCHIP_BUILDER_IMAGE` | RK3576 / RV1126B 共享镜像的固定 digest | RK3588 需选择与当前源码锁文件匹配的 glibc 2.31 专用镜像 |
| `COSMO_ABI_TARGET_SYSROOT` | 未设置 | RK3588 Open 和 Protected 均需指定目标固件 sysroot 在容器内的只读挂载路径 |
| `COSMO_RK3588_RKLLM_ROOT` | 未设置 | RK3588 Protected 可选，指向容器内含头文件、运行库和许可证的 RKLLM SDK |
| `COSMO_RKNN_ARTIFACT_MANIFEST` | 平台 profile 中的清单 | 选择带来源、哈希、用途和许可证的模型 bundle；商业/专有输入应指向 ignored 任务目录中的独立清单 |

构建器还使用与 Sophon 相同的 npm 缓存/重试变量。RV1126B 的 `include` 构建会从
选定 artifact manifest 生成并校验 `output/platform-artifacts/rv1126b/resource-overlay`；
`preserve` 不携带模型，构建结果不能替代模型交付或设备验收。RV1126B 的默认清单是 AGPL-3.0
社区示例，不属于商业模型交付；商业/专有模型必须使用独立清单和许可记录。

RK3588 的平台配置没有默认示例模型清单。首次随包提供模型可设置 `COSMO_RKNN_ARTIFACT_MANIFEST`，也可使用带清单的已校验覆盖目录。参数和挂载示例见 [RK3588 构建说明](./build.md#rk3588)。Protected 命令和各芯片支持范围见[高级构建选项](./build.md#高级构建选项)。

## 资源目录

| 构建路径 | 资源目录 |
| --- | --- |
| x86 Docker | `data/resource/aiboxresource_x86` |
| Sophon BM1688 | `data/resource/aiboxresource_bm1688` |
| Sophon CV186X | `data/resource/aiboxresource_cv186x` |
| Rockchip RK3576 | `data/resource/aiboxresource_rknn` |
| Rockchip RK3588 | `data/resource/aiboxresource_rknn` 共享模板，目标资源默认位于 `output/platform-artifacts/rk3588/resource-overlay` |
| Rockchip RV1126B | `data/resource/aiboxresource_rknn` 共享模板 + `model-artifacts/rv1126b` 社区示例清单；目标 overlay 自动生成 |

构建脚本把选定目录作为 `RESOURCE_DIR` 交给安装规则。不同芯片的二进制产物仍必须
独立生成和验证，但算法、配置模板及 staging 代码保持共享。模型包会携带
`resource/model-bundle.json` 及对应许可证，包审计同时校验模型清单、大小和 SHA-256。

## 运行目录

| 路径 | 说明 |
| --- | --- |
| `/appfs/cosmo_wander/cwai_data` | 默认应用安装目录 |
| `/data/cwaiuserdata` | Sophon 和 x86 默认用户数据根；x86 挂载命名卷 |
| `/userdata/cwaiuserdata` | RK3576、RK3588 和 RV1126B 默认用户数据根，`/userdata` 须为可写持久化挂载点 |
| `<数据根>/log/logs` | 应用日志 |
| `<数据根>/upgrade` | 升级暂存目录 |
| `<数据根>/tmp/*` | nginx 临时目录 |

设备部署可以通过 `COSMO_APP_DATA_DIR` 和 `COSMO_DATA_DIR` 覆盖应用/数据根目录；覆盖值必须是
受控的绝对路径，并与服务配置和持久化策略一致。

## 告警输出联动

在联动策略的“业务处理”中添加“告警输出联动”，接在绑定算法的告警数据节点之后。
组件参数为逻辑输出通道（1–64）和持续时长（1–600 秒，默认 5 秒）。页面只列出当前已配置且可访问的输出通道。通道编号范围不代表
设备实际输出数量。同一通道重复告警会延长保持时间，到期后复位，各通道独立计时。

板卡接线配置位于用户数据根目录下的 `conf/linkAge/alarmOutputs.json`，修改后需重启应用。
以下仅说明配置格式，GPIO 编号和有效电平必须来自实际板卡确认：

```json
{
  "outputs": [
    { "id": 1, "gpio": 42, "activeLow": false }
  ]
}
```

`id` 对应组件中的通道编号，`gpio` 为已导出的 Linux sysfs GPIO 编号，`activeLow` 为
必填布尔值。通道编号和 GPIO 编号都必须唯一。应用需要对该
GPIO 的 `value` 文件具有写权限，且板卡已将其设为输出方向；应用不会自动导出 GPIO、
修改方向或修改内核 `active_low`。网络策略只引用逻辑通道，不接收 GPIO 路径。

| `activeLow` | 告警期间的 GPIO 物理电平 | 空闲时的 GPIO 物理电平 |
| --- | --- | --- |
| `false`（高电平有效） | 1 | 0 |
| `true`（低电平有效） | 0 | 1 |

表中是板卡控制引脚的物理电平，不是 ALARMOUT 端子向外提供的电压。内核 `active_low=1`
会反转 sysfs `value` 的含义，控制器会进行换算；不能只根据读到的 `value` 判断物理电平。
高电平有效且内核 `active_low=0` 时，一次 5 秒告警应使 `value` 从 0 变为 1，最后一次
触发至少 5 秒后恢复为 0。后续告警会延长保持时间。

### 部署与启动状态

标准启动流程在旧引擎停止后，优先使用包内显式选择的板卡配置；未选择时调用
`scripts/prepare_alarm_outputs.py`：检查全部映射的
GPIO 方向和极性，然后将输出设为空闲，再启动引擎。板卡仍须先完成 GPIO 导出和方向设置。
安装生成的应用服务排在 `rc-local.service` 之后；使用其他 GPIO 初始化服务时，需相应配置启动顺序。

已有 `alarmOutputs.json`（包括空数组）始终保留，不会被默认值覆盖。配置缺失时，仅为
同时满足下列特征的四路 PhotoMOS 板卡生成通道 1–4 → GPIO 96–99、高电平有效的映射：
设备树同时声明 `rockchip,rk3576-evb1-v10` 和 `rockchip,rk3576`，且 `rc.local` 包含
四个独立的 `RLY_CTL0_GPIO3_A0` 至 `RLY_CTL3_GPIO3_A3` 注释及对应 GPIO 的唯一电平赋值，且这四路的内核 `active_low=0`。
该路径同时把这些启动赋值调整为 0；映射写入失败会恢复启动脚本。不能仅凭 RK3576 芯片名称套用这些引脚。
BM1688/CV186X 的已适配四路板卡需在构建时设置
`-DCOSMO_ALARM_OUTPUT_BOARD=sophon-four-relay-v1`（默认 `none`）。包内标记使启动流程改用
`scripts/prepare_sophon_alarm_outputs.py`，核对 GPIO 控制器、占用和引脚复用后导出缺失引脚，
初始化为低电平，并仅在映射缺失时创建配置。复用不符会报错，不会自动切换引脚功能。
自定义或禁用映射不会被覆盖；初始化失败只记录警告，应用继续启动，由公共状态检查报告不可用通道。

| 适配板卡 | 输出通道 1 / 2 / 3 / 4 的 GPIO | 有效电平 |
| --- | --- | --- |
| 上述 RK3576 四路板卡 | 96 / 97 / 98 / 99 | 高 |
| 显式选择的 BM1688 四路板卡 | 389 / 390 / 480 / 347 | 高 |
| 显式选择的 CV186X 四路板卡 | 389 / 390 / 480 / 347 | 高 |

三款使用同一套联动、持续时间和状态检查逻辑；表格只适用于匹配的板卡，不代表同芯片所有整机。
升级包仍按目标芯片分别构建。ALARM IN 不在此功能范围内。其他板型由设备管理员按原理图配置映射，再重启应用。

保存含输出节点的策略及启用策略前，后台会检查该通道映射、输出方向、内核极性和写权限，
不可用时返回 `AlarmOutputUnavailable`。启动时遇到硬件不可用的旧策略仍保留原内容和启停设置，
页面单独显示异常原因，避免把“已启用”误认为“输出正常”。可关闭此类策略，但不能重新启用，直到检查通过。
检查不会触发输出；读取映射的引擎自身也不会更改 GPIO 状态。检查通过只代表控制接口可访问，不能替代端子测量。

### 联动验收与排查

确认策略开启且告警匹配绑定的算法和通道，再观察输出变化和持续时间后的复位。
算法产生告警本身不代表该策略已执行；策略开关也不代表物理输出当前处于有效状态。
出现 `AlarmOut ... has no board mapping` 时检查本地配置并重启应用；其他 `AlarmOut`
错误应结合输出方向、写权限以及激活或复位失败信息排查。

GPIO 读回只能确认控制侧状态，端子的实际通断或输出电气形式仍需按整机原理图测量。
隔离开关型输出通常只接通或断开外部回路，并不主动提供供电电压；固态光继电器也不能以
是否发出机械动作声作为验收依据。

缺少或无效的板卡配置不会启用输出；权限不足或写入失败会记录错误。运行期间复位失败
会重试，正常停止时会尝试复位。强制终止、断电或硬件故障时的触点状态需要由板卡设计保障。

## 端口

| 端口 | 说明 |
| --- | --- |
| `8080` | x86 Docker 默认 Web 主机端口 |
| `80` | 容器内 nginx |
| `8000` | 后端 HTTP；x86 Compose 对主机只发布同号 UDP 设备发现端口 |
| `9000` | 后端 WebSocket；通常经 nginx 访问 |
| `1936` | SRS RTMP |
| `1985` | SRS API |
| `18088` | SRS HTTP stream |

## 流媒体变量

`scripts/run_start.sh` 设置以下默认值：

```bash
COSMO_STREAM_PLAY_MODE=srs
COSMO_STREAM_RTMP_BASE=rtmp://127.0.0.1:1936/live
COSMO_STREAM_RTC_API_PORT=1985
COSMO_STREAM_HTTP_PORT=18088
```

macOS Preview 覆盖 `COSMO_STREAM_PLAY_MODE=httpflv-srs`，并继续使用 `18088` 播放 HTTP-FLV。

## CMake Cache 设置

以下值可通过 `-D<名称>=<值>` 配置，但推荐通过仓库构建脚本选择兼容组合：

| 名称 | 类型 / 默认值 | 说明 |
| --- | --- | --- |
| `COSMO_TARGET_ARCH` | `STRING` / `aarch64` | `aarch64` 或 `x86_64` |
| `COSMO_TARGET_CHIP` | `STRING` / 空 | 记录目标芯片；后端脚本传入受支持值 |
| `BUILD_TESTS` | `BOOL` / `OFF` | 构建 `cosmo-tests` |
| `COSMO_ENABLE_COVERAGE` | `BOOL` / `OFF` | 为测试构建启用 gcov |
| `COSMO_DEV_MODE` | `BOOL` / `OFF` | 关闭看门狗等生产行为，并启用开发日志输出 |
| `COSMO_NN_USE_SOPHON_BACKEND` | `BOOL` / `ON` | Sophon 推理后端 |
| `COSMO_NN_USE_CPU_BACKEND` | `BOOL` / `OFF` | ONNX Runtime CPU 后端 |
| `COSMO_NN_USE_RKNN_BACKEND` | `BOOL` / `OFF` | Rockchip RKNN 后端 |
| `COSMO_MEDIA_USE_SOPHON_BACKEND` | `BOOL` / 派生默认 | Sophon 媒体后端 |
| `COSMO_MEDIA_USE_CPU_BACKEND` | `BOOL` / 派生默认 | FFmpeg 软件媒体后端 |
| `COSMO_MEDIA_USE_ROCKCHIP_BACKEND` | `BOOL` / 派生默认 | Rockchip MPP/RGA 媒体后端 |
| `COSMO_ENABLE_OPENH264` | `BOOL` / 派生默认 | x86 CPU 媒体路径默认开启，可显式配置 |
| `COSMO_MODEL_GUARD_BUILD_PROFILE` | `STRING` / `public-runtime` | `public-runtime` 或 `production-release` |
| `COSMO_PACKAGE_MODELS` | `STRING` / `include` | `include` 或 `preserve` |

三个 NN 后端必须且只能启用一个；三个媒体后端也必须且只能启用一个。Sophon 媒体后端要求
Sophon 推理运行时，Rockchip 媒体后端要求 aarch64 目标。

以下为自动派生或固定内部值，不应由调用者覆盖：

| 名称 | 当前行为 |
| --- | --- |
| `COSMO_OPENH264_USE_ASM` | 固定为 `OFF` |
| `COSMO_MODEL_GUARD` | Sophon 推理后端为 `ON`，其他推理后端为 `OFF` |

## 告警图片隐私保护

在视频接入中选择摄像头，打开具体服务的服务配置，进入“告警图片隐私保护”。默认关闭；启用后可选择打码类别和马赛克强度。设置按摄像头及服务保存，不需要另外部署检测算法。

系统使用告警图片同一帧的完整检测框，对选中类别的整个目标打马赛克，包括告警区域外和未触发告警的目标。红色告警框仍表达原来的告警含义。打码在图片编码、保存和推送之前完成，告警场景图及其目标裁剪图均使用处理后的副本。

如果缺少同帧完整检测结果、所选类别不可用或图片处理失败，保留告警事件，但不保存或提供受影响的图片。有效的零目标检测与检测结果缺失会分别处理。模型漏检的目标无法自动打码，请用实际场景确认覆盖效果。

此设置仅作用于新告警图片，不处理历史告警、实时预览、录像、发给外部大模型的请求图片或注册底库图片。开启前请按实际业务确认这些输出的使用范围。
