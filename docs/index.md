---
layout: home

hero:
  name: CosmoEdge
  text: 文档中心
  tagline: 面向边缘 AI 引擎、场景配置、模型接入和系统集成的项目文档。
  image:
    src: ./assets/hero.gif
    alt: CosmoEdge running multiple edge AI pipelines
  actions:
    - theme: brand
      text: 开始五卷教程
      link: /tutorials/
    - theme: alt
      text: 构建指南
      link: /guide/build

features:
  - title: 教程
    details: 按卷组织，从设备上手、场景配置、VLM / DINO、Pipeline 编排到第三方模型移植。
  - title: 社区案例
    details: 收录贡献者提交的操作案例和实践记录，并与官方教程分层维护。
  - title: 构建、部署与排障
    details: 记录 x86 Docker、Sophon 和 Rockchip 的构建与部署方式，以及运行目录、端口、服务配置和故障排查。
  - title: 参考与开发
    details: 覆盖 API 类别、模型资源、前端工程、C++ 后端开发和 CI 质量检查入口。
---

## 当前内容

第一版文档站接入现有五卷教程，并补充当前项目可确认的构建、部署、架构、API、模型资源和开发入口。教程中部分内容会随着公开仓库整合继续完善；构建和部署类文档以当前仓库脚本为准。

## 阅读路径

需要定制模型或让 AI 助手使用已有设备时，从[配套工程：训练 Skill 与 Connect](guide/companion-projects.md)选择入口。两个工程分别发布，文档页说明各自的版本、使用条件与验证范围。

1. 第一次体验 CosmoEdge，请从[卷一：快速上手](tutorials/01-quickstart/quickstart.md)开始。
2. 需要确认当前构建命令，请阅读[构建指南](guide/build.md)。RK3588 设备可直接查看[源码构建与取包步骤](guide/build.md#rk3588)。
3. 需要了解运行目录、端口和服务进程，请阅读[部署指南](guide/deployment.md)。
4. 需要理解项目结构，请阅读[架构概览](guide/architecture.md)。
5. 需要排查运行问题，请阅读[故障排查](guide/troubleshooting.md)。
6. 需要阅读或贡献社区实践，请从[社区操作案例](community/cases/index.md)开始。
7. 需要对接接口或模型资源，请阅读[API 概览](reference/api.md)、[字段级 API 参考](reference/api-fields.md)、[MQTT 接入参考](reference/mqtt.md)、[HTTP Webhook 参考](reference/webhook.md)和[模型与资源](reference/models.md)。
8. 需要参与开发，请先阅读[贡献者上手路径](development/contributing.md)，再按需查看[前端工程](development/frontend.md)、[后端开发](development/backend.md)和[CI 与质量检查](development/ci.md)。
9. 需要维护前端术语和紧凑文案，请阅读[I18N Glossary](i18n/GLOSSARY.md)和[Short Scope Rules](i18n/SHORT-SCOPES.md)。
