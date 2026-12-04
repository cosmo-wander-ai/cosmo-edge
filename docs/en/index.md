---
layout: home

hero:
  name: CosmoEdge
  text: Documentation Center
  tagline: Project documentation for the edge AI engine, scenario configuration, model integration, deployment, and development.
  image:
    src: ../assets/hero.gif
    alt: CosmoEdge running multiple edge AI pipelines
  actions:
    - theme: brand
      text: Start Tutorials
      link: /en/tutorials/
    - theme: alt
      text: Build Guide
      link: /en/guide/build

features:
  - title: Tutorials
    details: Five guided tutorials from first boot, scenario configuration, VLM / DINO, pipeline orchestration, and third-party model porting.
  - title: Community Cases
    details: Contributor-submitted recipes and field notes kept separate from the official tutorials.
  - title: Build, Deploy, Operate
    details: Confirmed build commands, runtime layout, processes, ports, configuration, and troubleshooting notes.
  - title: Reference and Development
    details: API references, model resources, frontend/backend development, and CI quality checks.
---

## Reading Path

To customize a model or let an AI assistant use an existing device, start with [Companion Projects: Training Skill and Connect](guide/companion-projects.md). The two projects have separate releases; the guide explains versions, prerequisites, and validation scope.

1. First-time users should start with [Volume 1: Quick Start](tutorials/01-quickstart/quickstart.md).
2. To confirm build commands, read the [Build Guide](guide/build.md). For an RK3588 device, go directly to [building and verifying its package](guide/build.md#rk3588).
3. To understand runtime paths, ports, and services, read the [Deployment Guide](guide/deployment.md).
4. To understand the project layout, read the [Architecture Overview](guide/architecture.md).
5. To troubleshoot runtime issues, read [Troubleshooting](guide/troubleshooting.md).
6. To read or contribute community workflows, start with [Community Recipes and Cases](community/cases/index.md).
7. For integrations, read [API Overview](reference/api.md), [API Fields](reference/api-fields.md), [MQTT Reference](reference/mqtt.md), [HTTP Webhook Reference](reference/webhook.md), and [Models and Resources](reference/models.md).
8. For development, start with the [Contributor Guide](development/contributing.md), then read [Frontend Development](development/frontend.md), [Backend Development](development/backend.md), and [CI and Quality Checks](development/ci.md) as needed.
