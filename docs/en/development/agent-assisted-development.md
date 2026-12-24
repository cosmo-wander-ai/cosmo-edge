---
title: Agent-Assisted Development
description: Delegate CosmoEdge extension work to a coding agent in an isolated development environment and receive verifiable deliverables.
prev:
  text: CI and Quality Checks
  link: /en/development/ci
next: false
---

# Agent-Assisted Development

You can hand the CosmoEdge development task you already need to do to the coding agent you already use,
such as Codex, Claude Code, or Copilot. Open this repository on a development machine isolated from
production, then grant access through that agent's existing workspace and terminal controls. You do not
need a CosmoEdge-specific agent, a new authorization service, or prior knowledge of prompts and script
arguments.

Your business task decides whether the deliverable is code, configuration, model artifacts, or deployment
material, and which device it must serve. Chip flags, precision, compiler releases, containers, scripts,
and repository examples are usually implementation choices, not knowledge you need before describing the
task. Tutorials, examples, templates, and scripts are assets the agent may reuse, not one mandatory answer.

## Say the Task Directly

For training from data, or letting an AI assistant query an existing device's alarms, retrieve images,
and request confirmed detection start/stop, see [Companion Projects: Training Skill and Connect](../guide/companion-projects.md)
to choose an entry point and check its separate version.

For object-detection customization starting from data, install the independent
[CosmoEdge training-assistance Skill](https://github.com/cosmo-wander-ai/cosmoedge-training-skill).
Provide the business goal, the full available dataset, and computing resources. The agent checks
conditions, proposes a plan, and chooses annotation, training, and evaluation methods for the actual
materials. It asks specific questions when business definitions or execution conditions need clarification,
and can reuse existing labels, models, and projects. Tasks requiring application validation also check and
integrate with the target CosmoEdge environment. See that repository for installation, cases, and tested scope.

The Skill's training assistance and the model-conversion executor described here are maintained separately.
Model conversion still follows the task assessment and environment checks below.

Open the repository, start your usual coding agent, and describe the work as you would to a developer:

- “I have a trained person-detection model and 20 sanitized test images. It needs to run on an isolated
  test device matching the field hardware. Missing fewer people matters more than maximum throughput;
  one real-time stream is enough. The model, training notes, and device model are in the directories I
  identify. Inspect the materials and development environment, choose an implementation path, and return
  an importable model, changes, and verification conclusions. Do not connect to production.”
- “My test service must receive CosmoEdge alarms and write them to our existing ticket system. The API
  description and test account are available through the secure mechanism. Reuse repository assets,
  complete a local integration test, and return code, operating notes, and failure-case evidence.”
- “Operators often enter this setting incorrectly. Add an early warning and reject obviously invalid
  values while keeping the existing interaction style, then verify the build.”
- “I do not know whether this machine is ready. Inspect it read-only first. If it is unsuitable, tell me
  what isolated environment to prepare; do not install or change system configuration.”

Usually you only need four things: the business outcome, available materials, target/test context, and
acceptance preference. You do not need to select ONNX, BM1688, F16, a Docker image, or a script first.
Known technical constraints are useful optional input. Otherwise provide the device model or non-sensitive
device information. The agent recommends a route from the material, repository, actual environment, and
current official instructions. If no reliable mapping exists, it keeps that layer unverified.

When work must run on another isolated development machine, the direct path is to give the agent the host,
account, password, and requested action together in the current private interaction: “Connect to this Linux
development machine, inspect model-conversion readiness read-only, and continue if it is ready; here are the
host, account, and password.” That sentence already authorizes this task's remote connection and, when a
model is named, transfer of that model. The agent must not require an SSH key, alias, or authorization form.

This is a supported but risky development mode. The agent product may retain connection data in private
conversation history, so use only a production-isolated development machine, a temporary or least-privilege
account, and a rotatable password. Production credentials do not belong on this path.

The agent should not ask about technical facts it can discover. It should interrupt only for a consolidated
minimum question when business/material input changes the deliverable, no executable isolated environment
exists, or the next step needs new environment-change, remote-execution, model-transfer, or device-deployment
authority.

Local development, code review, questions, frontend work, and documentation use the repository's native
commands without a conversion task. The workflow below applies when a task combines customer or task-specific
model material with conversion, remote execution, model transfer, or test-device operations, as described
in the repository-root `AGENTS.md`.

## Optional Full Work Request

Use this longer version when you also want to make environment and authority boundaries explicit:

```text
Read the repository-root AGENTS.md first.
Task: <describe the business outcome, materials, test context, and expected deliverables>.
I authorize read-only checks needed for this task in the current development environment
and repository. File writes or dependency installation are limited to what I explicitly approve.
Inventory the materials and credible routes read-only first; do not make me preselect a compiler release,
container, or script. After recommending a route, inspect the actual execution environment. Continue if
ready. If repair is possible, list the change, impact, and rollback for approval. Otherwise tell me what
isolated environment to provide. State any repository capability gap.
Once ready, select the closest examples, templates, scripts, and code facts and record the differences.
Return deliverables, measured evidence, and unverified boundaries.
Do not treat development-machine authority as device or production authority, and do not request
production credentials.
```

For these model tasks, the agent briefly restates the objective and deliverables. It then runs the unified
`python3 tools/agent_workflow.py start` entry, safely copies the materials you named, creates the
record, and performs the first read-only route assessment. Only unresolved `needsInput` entries are
translated into an ordinary-language question.
When the user already requested connection and supplied credentials, the agent records sanitized remote
authority at the same time; host, account, and password are not copied into task JSON. Connection data that
accidentally appears in record text is redacted instead of blocking the task.

Run these Python CLIs from the repository root. On Windows, replace `python3` with `python` or
`py -3`; the arguments are identical.

This is an illustrative command for the agent, not something the user must copy. If the target chip is
unknown, the agent omits that option and lets assessment ask for target context:

```bash
python3 tools/agent_workflow.py start \
  --objective "Make this detector run on an isolated test device and return reviewable evidence" \
  --material /secure-input/person-detector.onnx \
  --target-chip bm1688 \
  --remote-linux \
  --user-requested-remote-access
```

Run records live under the Git-ignored `output/agent-runs/<run-id>/`. That directory must still never
contain passwords, tokens, private keys, or credential-bearing URLs. Use isolated checkouts or workspaces
for different customers on a shared development machine.

## How Route Selection and Environment Admission Work

The unified entry first calls `assess` to inventory materials, the current host, repository facts, and
authority, then compare credible routes. After task or authority changes, the agent refreshes it with
`python3 tools/agent_workflow.py assess`. Coverage in
current official upstream instructions makes a route eligible to assess; it does not prove that this
machine is ready. After selecting a route, `doctor` checks only the architecture, resources, runtimes, and
callable tools required by this task. This read-only phase does not install software, pull images, start
services, change groups, or elevate privileges.

Assessment records the unambiguous source model and target chip in `resolvedParameters` in
`route-assessment.json`. Resolve ambiguous models or chips before proceeding. Once the route is `READY`,
`doctor`, conversion, and verification use that selection. Route readiness allows environment checks.
The agent still needs the actual input shapes, preprocessing, precision, and other model settings before conversion.

Rerun `assess` and `doctor` after changing the task, authority, or source model. Rerun `doctor` when
the selected backend's scripts, platform configuration, calibration inputs, or toolchain change.
Ordinary conversions can reuse admission across unrelated documentation or other backend edits.
Older reports without input digests still require the original checkout state.
`npm run docs:verify` checks tutorial terminology separately from chip compatibility.

Remote connection is an environment-discovery action and does not wait for every business input to become
`READY`. Once the task record is current, the user explicitly requested connection, and assessment has not
declared the route unsupported, the agent can run:

```bash
python3 tools/remote_access.py \
  --contract output/agent-runs/<run-id>/task-contract.json \
  --host <development-host> \
  --user <development-account>
```

OpenSSH then asks for the password in the interactive terminal. The agent enters the password supplied in
the current private interaction. It never becomes a script argument or run record. Host and account may be
visible in the agent product's conversation/terminal history, while the repository stores only a sanitized
connection result. Inspect read-only after login; `doctor` still waits for a fully `READY` route assessment.

Route assessment can return `READY`, `NEEDS_INPUT`, `NEEDS_ENVIRONMENT`, or `UNSUPPORTED`; users do not
need to memorize these states. `needsInput` exists so the agent can generate the minimum question. The
actual execution-environment check may return:

| Script result | Meaning | Next action |
| --- | --- | --- |
| `READY` | This development machine meets the task requirements | Freeze its identity and continue |
| `REPAIRABLE` | The machine can be completed, but that changes the environment or needs new authority | Review the exact change and impact before approval |
| `NEEDS_ENVIRONMENT` | Architecture, resources, hardware, or permissions cannot be safely completed here | Provide a machine matching the report |
| `UNSUPPORTED` | The repository or known toolchain has no credible implementation path | Record the capability gap; do not substitute a nearby example |

These are script outputs, not words users must put in a prompt. Code, frontend, or integration work without
a dedicated profile still uses the repository's native build and test commands. Missing a specialized
profile alone never makes a task unsupported.

A missing item does not automatically mean the customer's machine is unsuitable. The agent must first
cross-check the current repository instruction, its authoritative upstream source, and the actual command
entry points. This separates a genuinely missing dependency from a repository instruction that mistakes
a base environment for a complete toolchain. When a check's `owner` is `repository`, fix the documentation,
generated contract, or script and rerun validation before asking the customer to install anything. For
example, `sophgo/tpuc_dev` provides a TPU-MLIR base environment; the conversion path is not `READY` until a
callable `tpu_mlir` package and compiler commands are present. Conversely, an official-compatible route
must not be blocked merely because its directory, entry-point layout, or release differs from one example.
Admission freezes the actual package version, image digest, command paths, and hashes used by this run.

Windows can remain the host for the agent, repository inspection, material preparation, and task
orchestration. The Linux requirement for Sophon TPU-MLIR comes from that compiler ecosystem; it does not
mean CosmoEdge as a whole is unsupported on Windows. Prefer an isolated Linux x86_64 environment, local,
containerized, or remote as conditions allow. Treat WSL or another compatibility layer as an explicit
experimental route with tool, filesystem, and device-access risks.

## Keep Authority Coarse-Grained

The mechanism distinguishes only four action classes when needed: changing the development environment,
remote execution, model transfer, and test-device deployment. They are risk gates, not a form the user must
fill. The agent consolidates missing grants for one stage and states the target, impact, and recovery plan.
Workspace access does not imply any of these actions and authority does not carry between tasks.

If one user message supplies development-machine connection details and explicitly asks to connect, inspect,
or begin development, it already confirms this task's `remote-execution`. When the task also names a model
to upload, it confirms `model-transfer`. `start` records those sanitized grants without asking again. Ask
once only when connection details are pasted without a requested action.

After the user confirms in ordinary language, the agent records the coarse grant for this task, for example:

```bash
python3 tools/agent_workflow.py authorize \
  --contract output/agent-runs/<run-id>/task-contract.json \
  --grant remote-execution \
  --grant model-transfer \
  --confirmed-by-user \
  --target-reference "isolated Linux development environment"
python3 tools/agent_workflow.py assess --contract output/agent-runs/<run-id>/task-contract.json
```

`--confirmed-by-user` records a confirmation already obtained and does not let the agent invent authority.
After the task record and grant exist, connect through `python3 tools/remote_access.py`. Installing dependencies, pulling an
image, using `sudo`, changing system configuration, and device deployment still require an impact statement
and any additional authority when they actually become necessary.

The user may provide an isolated development-machine account and password in the current private task
interaction. The agent may enter the password only into OpenSSH's hidden interactive prompt. It must not be
appended to a command, URL, environment variable, task JSON, evidence, documentation, or Git. Records contain
only the action class and sanitized target reference. Temporary accounts, network isolation, and password
rotation control the remaining conversation-retention risk.

## Selectable Repository Assets

| Area | Current assets | Boundary |
| --- | --- | --- |
| Model conversion | [Model Porting Guide](/en/tutorials/05-model-porting/model-porting), ONNX preflight, conversion/evidence scripts, model templates, and the example index | BM1688/F16 is the first preferred deep path; every other chip needs independent mapping and evidence |
| HTTP alarm integration | `test/push-test-service`, [HTTP Webhook Reference](/en/reference/webhook), and related API code | Available through the general workflow; no equally deep executor or measured example in the first version |
| Frontend development | `src/web/`, existing components, and build commands | Follow the requested UI task; do not route it through model conversion |
| Core engine | `src/`, build scripts, and Catch2 tests | Linking an issue is optional. Upstream core changes still require review and applicable hardware evidence. |

Model-conversion example promotion is currently **Beta**. Official promotion is represented only by an
actual entry in `test/agent/examples/model-conversion/index.json` whose status is `conversion-verified`,
whose lifecycle is `active`, and whose verification seal remains valid. A short code is only an evidence-
chain reference; its presence in a file does not by itself prove that the seal is still valid. Revocation
changes lifecycle to `revoked` and preserves historical recordings and seals, but removes the example from
official selection and compatibility claims. An empty index means no official example currently meets
these conditions. Normal candidates can still return complete, partial, or unverified results against
their own acceptance.

## When the Deliverable Lives in Another Project

Data collectors and integration services often belong to your own project. Clone CosmoEdge beside that
project, expose both directories to the agent, and add:

```text
Read the adjacent CosmoEdge AGENTS.md and API reference first, then implement in my project.
Use CosmoEdge test/push-test-service for integration; do not connect to a real device.
```

CosmoEdge then provides the interface contract, mock service, and acceptance facts. Your business code
stays in your repository, while run records remain under CosmoEdge `output/agent-runs/` so customer context
does not enter public repository rules.

## Reference Path: Make a Model Run on a Test Device

For “make this person-detection model run on the specified isolated test device, prioritize fewer misses,
and return an importable artifact and verification conclusion,” the agent should:

1. Inventory the supplied model, training/export notes, test samples, and device information. Infer format,
   target mapping, I/O, and preprocessing from inspectable facts; ask only about an unresolved fact that
   changes the deliverable.
2. Run `python3 tools/agent_workflow.py start` to copy named materials into the Git-ignored private run, create the task
   record, compare credible local-Linux and remote-Linux routes, and identify any coarse-grained authority
   gap. A Windows host is not mislabeled as product unsupported.
3. Direct conversions need no `asset-selection.json`. When reusing tutorials, examples, or templates,
   list them in `selectedAssets` and record applicability and differences in `differences` in this private
   file. Verification uses the snapshot captured in the execution manifest.
4. Consolidate unresolved business, environment, and authority questions. After user confirmation, record
   coarse authority and rerun `assess`; the user writes no Schema, authority JSON, or toolchain release.
5. Run `python3 tools/agent_workflow.py doctor` in the Linux environment that will execute the conversion. It discovers
   compatible capabilities and uses `compatibility-matrix` to compare the target chip, artifact, and
   repository facts. Explicit conflicts fail; missing facts remain unverified. It freezes actual releases,
   paths, and hashes after admission and never pulls an image or installs a dependency.
6. Run `python3 tools/conversion_workflow_dispatch.py convert`. It calls `tools/check_onnx_model.py`, then invokes
   `model_transform` and `model_deploy` through the admitted TPU-MLIR package, Python, and command identity.
   Docker participates only when the task selects a complete-toolchain image. Generated files do not
   overwrite existing model resources.
7. Run `python3 tools/conversion_workflow_dispatch.py verify` to recheck source and artifact hashes and produce machine-readable
   `evidence.json` plus readable `evidence.md`. Ordinary verification ends here without issuing a seal.
   Reruns preserve earlier failures. Only a new measured pass or an explicit user waiver explains the later state.

Official Sophon examples require a frozen checkout. Verification attempts to issue `seal.json` only for
`verify --record-example <path>` or when the contract sets `acceptance.promoteExample` to `true`.
A seal alone does not promote an example. `verify --example <path>` only checks an existing example
and its seal without reissuing it. These commands still require `--contract`.

Candidate parameters come from this task, not a YOLOv8n example's fixed shape, class count, or hash. An
explicit request for another chip must not be rewritten as BM1688. Without independent evidence mapping
compiler option to runtime identifier and artifact, only chip-independent preparation can complete.

`.pt` and `.pth` files can enter the unified entry as materials to assess, but this release's formal
executor begins with ONNX. Export from the training framework is a separate stage: request a suitable ONNX
or separately assess the user's training project and an official export route. Do not install Ultralytics
ad hoc and present one temporary export as a supported capability.

The first conversion deliverable is `.bmodel + execution-manifest.json + evidence`. A `.bmodel` can continue
through **Add Model**, but it is not the `model.nn` file in a full import package and cannot become CENN by
renaming. Package directory, `config.json`, `model.nn`, and package checks enter scope only when the user
requests a complete package.

## Read the Verification Layers

| Layer | What it proves | What it does not prove |
| --- | --- | --- |
| ONNX preflight | Graph checking, zero-input ONNX Runtime smoke, and recorded I/O | Detection accuracy |
| Conversion artifact | The frozen toolchain generated the artifact and its hash/model info matches this candidate | Device import or sustained runtime |
| Tensor comparison | The toolchain compared outputs using a user override or the admitted tool's default tolerance policy, and recorded that policy | Business-dataset accuracy |
| Full-package check (S4) | When requested, CENN framing, embedded artifact identity, and configuration consistency supported by existing evidence | Device runtime or production compatibility |
| Device/business acceptance | Requires separately authorized test hardware, image/video runs, and accuracy evaluation | Never inherited automatically from a local pass |

Task completion and official-example promotion are separate conclusions. A missing second recording must
not turn a normal task that met its acceptance into failure. Conversely, local completion is not device or
production acceptance.

### Full-Package S4 Coverage

S4 follows the CENN v1 definition in `model_header_info.h`: the 80-byte header, version, segment count,
segment sizes, reserved fields, and actual file size. It then hashes each embedded bmodel in bounded
chunks. Each payload must match a bmodel whose identity was rechecked against this run's execution
manifest; the hash of the complete `model.nn` is not a payload identity. Renamed raw bmodels, non-model
text, damaged containers, and same-size replacement models return `FAIL`.

For the current executor's single bmodel and configuration, S4 compares `chip_type` and effective I/O
shapes with the frozen task contract. It rechecks the `modelInfo` report hash and direction-labelled
`input:` and `output:` shapes. `max_batch` defaults to 1, must be at least 1, and overrides the first input
axis as the engine does. Configured batch placeholders can resolve; other axes must still match the
frozen shapes. Preprocessing sizes follow known pipeline contracts: `yolov8_det` and `classify` use
`input_size`; affine `feature` preprocessing uses `output_hw`, and other feature branches use `input_size`.
Omitted values follow each pipeline's product defaults. Unimplemented pipeline size contracts remain
`UNVERIFIED` instead of requiring `input_size` universally. Explicit configuration or unambiguously
mapped report conflicts return `FAIL`. With the `yolov8_det` decoder and verified output shapes, label IDs must be unique and within the
decoder's class range. Intentional label subsets are allowed; no input size or class count is hardcoded.

Missing reports, unrecognized direction labels, ambiguous multi-network or multi-stage reports,
multi-model packages without per-segment configuration evidence, unsupported CENN versions, and
CEMC artifacts needing an authorized runtime return `UNVERIFIED`. Legacy encrypted magic
`01 00 01 ec` returns `FAIL`, matching the current production load policy. The local check does not decrypt
protected content. S4 `checks` records field-level observations and expectations; `unverifiedFields`
retains tensor names and dtypes, preprocessing values, label semantics, and device runtime as unchecked.
A local `PASS` covers only the deterministic checks above. Configuration readback, actual loading, and
image-result comparisons are still required during integration.

When a full package is required, S4 `FAIL` yields `FAILED`, and `UNVERIFIED` cannot yield `COMPLETE`.
A bmodel-only task continues to skip S4 without introducing a package requirement.

## Test-Device Risk

This path does not connect to or deploy onto a real device by default. Development-machine authority never
extends automatically to a device.

If you deliberately want the agent to operate a recoverable test device isolated from production, state
the exact target, read-only versus deployment scope, recovery method, and risk in the private session. Giving
a test-device IP, username,
and password to an agent is still a risky development experiment: product accounts may have write access,
and the agent host may retain conversation data. Prefer temporary or least-privilege accounts, network and
data isolation, and credential rotation after the task.

Credentials may appear in one private task interaction, but never put them in a reusable prompt template,
task JSON, `AGENTS.md`, documentation, command evidence, or Git. Production devices, production credentials,
and unrecoverable writes are outside this entry's
default support boundary.
