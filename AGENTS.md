# CosmoEdge Agent Guide

This file gives coding agents stable repository facts. Customer- or task-specific
information belongs only in the ignored `output/agent-runs/` directory. These
rules support agent-assisted work without changing the normal contributor
workflow.

## Branch naming

- Do not use the `codex/` prefix for new branches in this project.
- Use purpose-based names such as `feat/gb28181-onvif-access`, `fix/<topic>`,
  or `docs/<topic>`. Follow an explicit user-provided branch name.
- Do not rename unrelated existing branches unless the user requests it.

## Repository map

- `src/` — C++ engine, split by subsystem.
- `src/web/` — Vue 3 frontend.
- `docs/` — VitePress site; Chinese pages are at the root and English mirrors
  are under `docs/en/`. Navigation is in `docs/.vitepress/config.mts`.
- `scripts/` — build, run, validation, and packaging scripts.
- `tools/` — Python and Node utilities, including environment admission,
  task-scoped remote access, model conversion, and verification CLIs.
- `test/` — Catch2 tests and the HTTP/MQTT push test service.
- `data/resource/aiboxresource_bm1688/`, `data/resource/aiboxresource_cv186x/`,
  and `data/resource/aiboxresource_x86/` — platform-scoped Sophon and x86 model
  resources and templates.
- `3rd/` and `prebuild/` — third-party and prebuilt dependencies; do not edit.

## Full-device customer journey testing

When a user requests full, quick, or regression testing of a deployed CosmoEdge device
and supplies its platform login, follow
`test/customer-journey/skill/SKILL.md` (also installable as
`cosmoedge-full-test`). The versioned full casebook is
`test/customer-journey/CosmoEdge-客户旅程测试用例.xlsx`; the quick casebook is
`test/customer-journey/CosmoEdge-主要功能客户旅程测试用例.xlsx`.
`suite.json` and `quick-suite.json` are generated for review, never maintained
separately. `tools/customer_journey.py` freezes
both XLSX and execution schema, maintains per-case progress, and exports results
to a separate XLSX and HTML by stable case ID. The tool does
not perform browser actions itself: Codex must execute the specified steps and
record their evidence. Keep device accounts, material paths and run results in
the ignored private resource/run directory. Missing resources affect only their
dependent cases. Never substitute a precision-sample summary for the full case
ledger or label unexecuted cases as passed.

## When to use the model workflow

For ordinary local development, reviews, questions, and documentation, use the
relevant native checks below. No conversion contract, assessment, or doctor
report is required for that work.

When customer or task-specific model material is combined with conversion,
remote execution, model transfer, or test-device work, start this workflow
before any external or environment-changing command. Run the Python CLIs from
the repository root. On Windows, use `python` or `py -3` with the same arguments.

1. Restate the business outcome and deliverables. Run
   `python3 tools/agent_workflow.py start --objective ... --material ...` with
   the named materials to create the private contract and first assessment
   under `output/agent-runs/<run-id>/`. The agent owns this record. Infer
   technical choices from the material, target, code and official documentation.
   Ask one concise question only for unresolved `needsInput` items.
2. Record only granted actions. A development host and credentials plus an
   explicit connect/check/develop request grant task-scoped `remote-execution`
   and, for material named for that host, `model-transfer`. Pass
   `--remote-linux --user-requested-remote-access` to `start` without asking again.
   Credentials alone grant nothing. For additional grants, use
   `python3 tools/agent_workflow.py authorize --confirmed-by-user` only after
   confirmation. Keep the target, scope, impact and recovery plan for each
   applicable grant, including `environment-change` and `device-deployment`.
3. With the task record and remote grant, use `python3 tools/remote_access.py`
   in an interactive PTY for the requested read-only inspection, even when
   other business inputs are pending. Enter passwords only at the OpenSSH
   prompt. Never use raw `ssh`, `scp`, installation, `sudo`, conversion or
   deployment before the applicable record and grants exist.
4. For conversion, resolve one source model and target chip. Reuse this
   selection through doctor, conversion and verification. Once assessment is
   `READY`, run task `doctor` on the actual execution host. The first assessment
   already inventories the local host, so `doctor --baseline` is optional.
   Require a `READY` environment report and freeze the actual Python, package,
   image, callable tool identities and commands for the selected route.
5. Rerun `python3 tools/agent_workflow.py assess --contract ...` and doctor
   after contract, authority or source changes. Rerun doctor after changes
   to the assessment, selected toolchain, conversion scripts, configuration
   or calibration inputs. Unrelated checkout edits do not invalidate an
   ordinary input-scoped report.
6. Direct conversion needs no selection file. When reusing tutorials, examples
   or templates, list `selectedAssets` and explain applicability and differences
   in `differences` in the private `asset-selection.json` before conversion.
   Validate the requested deliverables against the task's own inputs and
   acceptance criteria. Examples do not dictate shapes, hashes, chips or outputs.

## Minimum checks by change type

| Change | Minimum check |
| --- | --- |
| C++ | `bash scripts/build_cpu_test.sh`, then `./build_cpu/cosmo-tests`; before submission run `scripts/format_check.sh` |
| Documentation | `npm run docs:verify` |
| Frontend | `cd src/web && npm ci && npm run build` |
| Sophon model conversion selected by assessment | `python3 tools/agent_workflow.py start --objective ... --material ...`, resolve and reassess any `needsInput`, then on admitted Linux run `python3 tools/agent_workflow.py doctor --task model-conversion --contract ...`, `python3 tools/conversion_workflow_dispatch.py convert --contract ...`, and `python3 tools/conversion_workflow_dispatch.py verify --contract ...` |
| Other task | Run the closest native checks and list anything unverified. Use a task contract only when the model workflow applies. |

## Engineering boundaries

- The inference backend is selected at compile time. x86 uses ONNX Runtime CPU
  and loads `model.onnx` directly. Sophon uses BMRT; a `.bmodel` is packaged
  inside `model.nn` (CENN) and cannot be turned into one by renaming.
- BM1688 and CV186X artifacts are not interchangeable. A chip name, compiler
  argument, runtime identifier, and artifact mapping must come from current
  repository facts or independent measured evidence. Doctor enforces this
  boundary through the `compatibility-matrix` check: an explicit mismatch fails,
  while missing facts remain `UNVERIFIED`.
- ONNX-to-bmodel conversion depends on an external, locally admitted TPU-MLIR
  package. Follow a route supported by current upstream instructions, but do not
  confuse route eligibility with local readiness. An optional `sophgo/tpuc_dev`
  image is only a base environment and is not the compiler. Accept compatible
  official layouts, then freeze the complete resolved package and command
  identity for the run.
  BM1688/F16 is the first preferred measured path. The example promotion
  mechanism is **Beta**. An entry is eligible for official selection only when
  its status is `conversion-verified`, its lifecycle is `active`, two real
  recordings pass the promotion rules, and its verification seal remains valid.
  Revocation changes lifecycle eligibility without deleting historical
  recordings or seals. An empty index is not a success claim and does not make
  unrelated development unsupported.
  Ordinary verification writes evidence without issuing a seal. For official
  Sophon evidence, freeze the full checkout and request seal issuance with
  `verify --record-example` or `acceptance.promoteExample: true`.
  `verify --example` checks an existing example without reissuing its seal.
- `.pt` and `.pth` training artifacts are accepted as task materials, but this
  release does not claim an automatic training-framework-to-ONNX executor.
  Assess that export as a separate stage or request a suitable ONNX; do not
  improvise an export command and call it the supported conversion path.
- x86 or mock success is not Sophon-device or production acceptance. Report
  conclusions by the layer actually tested.
- Preparing an upstream change to `src/nn/`, `src/infer/`, model templates,
  public APIs, new third-party dependencies, or a broad architecture follows
  the project's normal review process; an Issue is optional. An authorized
  customer fork may continue locally but must identify the divergence.

## Safety and evidence

- Development-machine authority covers only the workspace, commands, and writes
  explicitly granted by the user. It does not imply software installation,
  administrator access, device access, or production access.
- `--confirmed-by-user` and `--user-requested-remote-access` record authority
  already expressed in the current interaction; neither lets the agent invent
  authority. Supplying credentials without an action request is not enough.
- A user may provide an isolated development host, account, and password in the
  current private task interaction after the risk is stated. Use them only for
  the immediate interactive OpenSSH prompt. Never echo them, pass the password
  as a command argument/URL/environment variable, or persist raw connection
  data in the contract, run events, evidence, documentation, or Git. Sanitize
  record text instead of blocking the requested connection.
- Customer materials explicitly put in scope may be copied only into the
  current private, ignored run when the task needs them. Never place private
  streams, customer data, device serial numbers, private models, or new model
  binaries in repository-tracked paths or evidence text.
- Create run directories with private permissions. Redact credential-like
  arguments, environment variables, and URL user information before recording
  commands. Work only in the current run directory; isolate workspaces on
  shared or multi-customer machines.
- Unknown or untested facts remain unverified. Never replace them with guesses
  or promote a local result to a device or production claim.
- Windows can host the agent, repository inspection, material preparation, and
  route assessment. The Sophon TPU-MLIR conversion route executes in an
  isolated Linux x86_64 environment. Guide the user to local/remote Linux or an
  explicitly experimental compatibility layer; do not label CosmoEdge itself
  unsupported merely because this compiler ecosystem is Linux-oriented.
- A development-machine connection does not authorize `sudo`, dependency
  installation, global configuration changes, production access, or test-device
  writes. Ask only when one of those additional actions becomes necessary.
- Preserve prior failed attempts and data-flow status. A later unverified run
  must not erase an earlier failure; a measured pass may supersede it, or the
  evidence must record an explicit user-confirmed waiver.
- A missing named environment is not automatically a customer-machine defect.
  Recheck the repository instruction, its upstream source, and whether it names
  a base environment or a complete tool before requesting an installation. If
  the instruction is wrong, fix it and rerun the same admission and execution
  checks first.
- Normal task evidence only needs the environment summary, deliverables,
  redacted commands, observed results, and unverified boundaries needed for the
  user's acceptance. Official examples and release claims additionally require
  a frozen commit/tree, input and toolchain identities, artifact hashes,
  applicability, and repeat recordings.
- Documentation or pull requests that cite an official example or make a
  compatibility claim must include its verification-seal short code and refer
  to an `active` example. The short code locates a deterministic evidence-chain
  fingerprint; its presence alone does not prove that the seal is still valid.
  Treat revoked, missing, or invalidly sealed claims as unverified. A seal is not
  a cryptographic signature or device-acceptance claim.
