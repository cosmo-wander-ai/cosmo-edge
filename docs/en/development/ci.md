---
title: CI and Quality Checks
description: Entry points for documentation, frontend, C++, static analysis, and platform release-build checks.
prev:
  text: Backend Development
  link: /en/development/backend
next:
  text: Agent-Assisted Development
  link: /en/development/agent-assisted-development
---

# CI and Quality Checks

This page collects the quality-check entry points that already exist in the repository and can be gradually wired into CI. Before going fully public, it is recommended to put lightweight checks into GitHub Actions first, and to keep hardware-dependent or long-running checks as manual workflows or on self-hosted runners.

## Recommended Check Layers

| Layer | Check | Suggested Trigger |
| --- | --- | --- |
| Documentation site | `npm ci`, `npm run docs:verify` | PRs that change site inputs / manual |
| Frontend | `npm ci`, `npm test`, `npm run build` | PRs that change frontend inputs / manual |
| C++ formatting | clang-format 18 | PRs that add or modify C++ files / manual |
| C++ static analysis | `scripts/static_analysis.sh --cppcheck` | PRs that change analysis inputs or tooling / manual |
| CPU test build | `scripts/build_cpu_test.sh`, `build_cpu/cosmo-tests` | PRs that change x86 build or test inputs / manual |
| x86 Docker | [Build and start for the host environment](../guide/build.md#x86-docker-development-runtime) | Manual / before release |
| Sophon release package | [Select BM1688 / CV186X and the host entry](../guide/build.md#sophon-artifacts) | Manual / self-hosted |
| Rockchip release package | [Select RK3576 / RV1126B](../guide/build.md#rockchip-artifacts) | Daily at 02:12 Beijing Time / manual |

PR routing compares paths from the merge base, including deletions and both sides of renames. Mixed changes run the union of the checks for each path. Unclassified paths still trigger x86, docs, frontend, ScenarioBench, offline accuracy, and agent checks. Formatting and static analysis follow their own inputs.

- Customer journey tools and casebooks, the push test service, VLM evaluation tools, and package profile validation each run their own tests. Journey checks also compare both workbooks with the generated JSON. Only the two XLSX export tests are skipped when the Codex Node and Artifact Tool runtime is unavailable.
- Changes to the selector or either PR workflow run all suites and the routing regression. Changes limited to the formatting script or routing tests run only the routing regression, which exercises the formatter entry point.

- Changes limited to the existing PR template or the issue forms and configuration listed in `scripts/pr-validation-scope.py` retain routing and result reporting but skip the six suites. New templates follow the unknown-path fallback.
- Recognized model binaries and the RKNN model license skip the frontend checks. They still trigger agent checks and x86 checks where applicable. Resource templates, configuration and translations still trigger the frontend checks.
- Linux discovers all `test/agent/test_*.py` modules. Windows routing tests run unless every agent input is under `tools/rknn/`, is a listed RKNN-only test or is one of the RKNN artifacts above. Shared entry points, platform configuration, remote access and unknown inputs still trigger Windows tests.

`build-and-test` reports a result on every PR. It passes when routing succeeds and the x86 build either passes or is intentionally skipped. Run **PR Checks** or **Build and Test (x86)** manually to run all checks in that workflow.

## Documentation Site Checks

The root `package.json` drives the VitePress documentation site:

```bash
npm ci
npm run docs:verify
```

`docs:verify` runs:

1. `gitee:readme:check`: checks that the Gitee README matches its sources.
2. `check-model-porting.mjs` checks chip names and artifact formats in both model porting guides. This check only affects documentation verification.
3. `docs:build`: builds the complete VitePress site, checks internal links, and generates benchmark reports.
4. `benchmarks:v1.1:validate -- --output-root docs/.vitepress/dist/benchmarks/scenario-bench/v1.1`:
   directly validates benchmark sources and the reports from this build, including evidence,
   checksums, public-data boundaries, and links within the benchmark pack.

Local preview:

```bash
npm run docs:preview
```

Notes:

- Site inputs include README synchronization files, benchmark report generators, and historical benchmark data. ScenarioBench-only changes run the tool tests without requiring an update to the historical release manifest.
- `docs:verify` still checks the manifest digest format and report pack checksums. For a benchmark release or tool snapshot update, run `npm run benchmarks:v1.1:validate -- --check-current-tool` to also compare the current tool files with the SHA-256 digests in the release manifest.
- VitePress compiles tutorials and checks internal links. Dedicated scripts no longer constrain
  fixed pages' titles, H1 headings, navigation, image alt text, or frontmatter rendering.
- Full benchmark validation already checks sources, so `--source-only` is not repeated before the build.
  The option remains available for checking benchmark sources independently.
- Benchmark validation retains report completeness, data projections, evidence scope, checksums, and
  links within the pack without prescribing CSS classes or counts, titles, or explanatory wording.
- Dedicated scanning of website report URLs in READMEs and other documentation has been removed,
  including mapping those absolute URLs to local build targets. Report inventories and relative links
  within the benchmark pack are still validated.
- Dependency auditing may currently report npm dependency vulnerabilities; these should be evaluated separately before public release and the resolution recorded.

## Frontend Checks

The frontend project is located under `src/web` and ships with its own independent `package-lock.json`:

```bash
cd src/web
npm ci
npm test
npm run build
npm run resource-i18n:check
```

Notes:

- `npm test` uses Node's native test runner to run explicitly listed test entrypoints serially,
  covering API, request, parameter, flow, and component behavior. Frontend CI runs it before building.
  Run an individual file with `node --experimental-vm-modules --test scripts/<test-file>.mjs`.
- The `prebuild` hook for `npm run build` runs only `i18n:check`, without implicitly running behavior tests.
- `i18n:check` directly checks bilingual key parity, short keys, and translation keys used in source files.
  Glossary documentation is maintained manually; its tables are no longer required to match runtime configuration.
- Dialog button wording is no longer restricted by a separate regex check. Component behavior and browser
  layout checks remain; the optional workflow no longer generates source or CSS variants to test those checks.
- `resource-i18n:check` verifies that resource-side internationalization content is in sync.
- If you modify resource text, run `npm run resource-i18n:sync` first, then review the diff.

## C++ Formatting Checks

The repository provides `scripts/format_check.sh`:

```bash
bash scripts/format_check.sh --check
```

Check only staged files:

```bash
bash scripts/format_check.sh --staged --check
```

Auto-format:

```bash
bash scripts/format_check.sh --fix
```

Notes:

- Manual full checks cover `.h` and `.cc` files under `src` and `test`, excluding build directories.
- The commit hook selects staged files with `--staged`. PRs run `bash scripts/format_check.sh --base-ref REF --check` for files added or modified between the merge base REF and HEAD. These modes are mutually exclusive. Both skip deletions and the `3rd`, `prebuild` and `node_modules` directories.
- The script requires clang-format 18. A failed Git query fails the check. A successful query with no matching files passes.

## C++ Static Analysis

The repository provides `scripts/static_analysis.sh`:

```bash
bash scripts/static_analysis.sh --cppcheck
bash scripts/static_analysis.sh --clang-tidy
bash scripts/static_analysis.sh --all
```

Notes:

- The hook, CI, and manual cppcheck checks all use this script. `--profile full` (the default) enables warning, style, performance, and portability. `--profile commit` enables warning. Both include the default error checks.
- The `full` profile uses Python 3 to verify `unusedStructMember` findings in project headers. A candidate is resolved only when Cppcheck's symbol data links a project reference to that declaration. Remaining enabled diagnostics and tool errors fail the check. Set `COSMO_CPPCHECK_REPORT_DIR` to an existing private directory to retain the raw XML, exit status, and field reference evidence.
- `--staged` checks staged `.h` / `.cc` files; `--base-ref REF` checks changed files under `src` / `test` between REF and HEAD. These options are mutually exclusive. CI passes the computed merge-base to `--base-ref`; deleted files are excluded.
- Direct `--cppcheck` invocation fails if the tool is missing. The hook and `--all` skip unavailable tools; `--all` aggregates failures from the checks it runs.
- `clang-tidy` depends on `build/compile_commands.json` and requires the corresponding build configuration to be completed first.
- `--summary` aggregates common compile warnings from `build.log`.

## CPU Test Build

Follow the [CPU test path](../guide/build.md#cpu-test-build) on a Linux x86_64 host using the
repository build container. Build `build_cpu/cosmo-tests`, then execute it separately and inspect
the result. This entry uses the CPU backend and ONNX Runtime and creates or links
`compile_commands.json`. Producing a binary is not a passing test result; builder and runtime
library settings are maintained in the Build Guide.

## x86 Docker Validation

The x86 development mode can be used for integration-level validation:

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

Before a release, confirm at minimum:

- The web console is reachable.
- Core service processes start normally.
- Common ports are not in conflict.
- The first-run experience path is not blocked.

## Sophon Release Package Validation

Select BM1688 / CV186X and the host environment in the [Build Guide](../guide/build.md#sophon-artifacts).
Each `build_output/<profile>/<chip>/` directory must contain one package, `TARGET_CHIP`, and
`SHA256SUMS`. The build produces an aarch64 test binary; executing it requires a matching
device and runtime libraries. Package auditing does not replace device acceptance.

## Rockchip Cross-Build Matrix

`.github/workflows/ci-build-rockchip.yml` uses the shared Rockchip Compose entry
for separate RK3576 and RV1126B matrix jobs. It runs on manual dispatches and
every day at 02:12 Beijing Time (18:12 UTC on the previous day). A schedule is
active only on the GitHub default branch.

For a local build, select one chip through the [Rockchip Build Guide](../guide/build.md#rockchip-artifacts).
Run in Bash on a Linux x86_64 host, then verify the selected target's package and checksums.

Before the chip matrix runs, one shared job checks script syntax, runtime paths, migration and upgrade behavior, package policy, and the media sysroot lock. Each chip then runs the following checks:

1. Builds one locked image from `Dockerfile.rockchip` and validates the shared
   Compose entry.
2. Cross-compiles, builds validation programs, and packages each chip from a
   clean `build_rknn/` directory.
3. Requires exactly one regular archive under `build_output/<chip>/` and checks
   its target marker, media profile, and SHA-256.
4. Confirms that `cosmo-tests`, `cosmo-rknn-backend-smoke`, and
   `cosmo-rknn-fastpath-qualify` are ARM aarch64 programs.
5. Requires RKLLM and its license in RK3576 and forbids them in RV1126B.
6. Uploads each package, identity files, checksum, and validation programs for
   7 days.

The RV1126B matrix uses `COSMO_PACKAGE_MODELS=include` and generates its overlay
from the archived AGPL-3.0 community example artifact manifest. It verifies
that both models, the bundle manifest, and the license reach the package. This
proves only that the public example package is buildable; it does not describe
those examples as commercial deliverables or proprietary models. Commercial or
proprietary models still require an independent manifest, an authorized build,
and board validation. Normal jobs have
only `contents: read`; only a manually dispatched publication job receives
`packages: write` and pushes a matrix-qualified shared image to GHCR. The hosted
x86 runner does not execute aarch64 programs.
