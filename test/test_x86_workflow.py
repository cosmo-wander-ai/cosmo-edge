"""Exercise shared PR routing and the x86 required result against Git fixtures."""
import itertools
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest


ROOT = Path(__file__).resolve().parents[1]
WORKFLOW = (ROOT / ".github/workflows/ci-build-and-test.yml").read_text()
PR_WORKFLOW = (ROOT / ".github/workflows/pr-checks.yml").read_text()
AGENT = {"agent", "agent_windows"}
SUITES = {"x86", "docs", "frontend", "scenario", "offline"} | AGENT
CHECKS = SUITES | {"format", "cppcheck"}


def job(name, workflow=WORKFLOW):
    jobs = textwrap.dedent(workflow.split("\njobs:\n", 1)[1])
    block = re.search(rf"^{re.escape(name)}:\n(.*?)(?=^(?:[\w-]+:|#)|\Z)", jobs, re.MULTILINE | re.DOTALL)
    return textwrap.dedent(block[1])


def steps(block):
    return re.split(r"(?m)^ +- ", block.split("steps:\n", 1)[1])[1:]


def step_script(job_name, step_id):
    for step in steps(job(job_name)):
        if re.search(rf"(?m)^ *id: {step_id}$", step):
            return textwrap.dedent(step.split("run: |\n", 1)[1])
    raise AssertionError(f"Missing workflow step {job_name}/{step_id}")


class X86WorkflowTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="x86 workflow ")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name) / "repo"
        self.root.mkdir()
        self.output = Path(temporary.name) / "github-output"
        self.git("init", "-q")
        self.git("-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid",
                 "-c", "commit.gpgsign=false", "-c", "core.hooksPath=/dev/null",
                 "commit", "--allow-empty", "-qm", "base")
        self.base = self.git("rev-parse", "HEAD")

    def git(self, *args):
        result = subprocess.run(["git", *args], cwd=self.root, text=True, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout.strip()

    def write(self, path):
        target = self.root / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text("fixture\n")

    def commit(self):
        self.git("add", "-A")
        self.git("-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid",
                 "-c", "commit.gpgsign=false", "-c", "core.hooksPath=/dev/null",
                 "commit", "--allow-empty", "-qm", "change")
        return self.git("rev-parse", "HEAD")

    def scope(self, expected, **env):
        self.output.unlink(missing_ok=True)
        result = subprocess.run(
            [sys.executable, str(ROOT / "scripts/pr-validation-scope.py")],
            cwd=self.root, text=True, capture_output=True,
            env={**os.environ, "EVENT_NAME": "pull_request", "BASE_SHA": self.base,
                 "HEAD_SHA": self.git("rev-parse", "HEAD"),
                 "GITHUB_OUTPUT": str(self.output), **env},
        )
        if expected is None:
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertFalse(self.output.exists(), "Failed detection must not publish a scope")
        else:
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            outputs = dict(line.split("=", 1) for line in self.output.read_text().splitlines())
            self.assertEqual(set(outputs) - {"base"}, CHECKS)
            self.assertTrue(all(outputs[key] in {"true", "false"} for key in CHECKS))
            self.assertEqual({key for key in CHECKS if outputs[key] == "true"}, expected)
            self.assertEqual(outputs["base"], "" if env.get("EVENT_NAME") == "workflow_dispatch" else self.base)

    def test_scopes_follow_suite_inputs(self):
        for path, expected in (
            ("docs/guide/build.md", {"docs"}),
            ("README.zh-CN.md", {"docs"}),
            ("scripts/runtime_supervisor.py", set()),
            ("test/test_runtime_supervisor.py", set()),
            ("scripts/copy-static-benchmark-assets.mjs", {"docs"}),
            ("src/web/src/App.vue", {"frontend"}),
            ("src/web/package-lock.json", {"frontend"}),
            ("scripts/build_npm_dependencies.sh", {"frontend"}),
            (".github/pull_request_template.md", set()),
            (".github/ISSUE_TEMPLATE/bug_report.yml", set()),
            (".github/ISSUE_TEMPLATE/new_form.yml", SUITES),
            ("tools/source_toolchain.py", AGENT),
            ("tools/remote_access.py", AGENT),
            ("tools/conversion_workflow_dispatch.py", AGENT),
            ("tools/rknn/agent_conversion_workflow.py", {"agent"}),
            ("config/rknn/platforms/rk3576.json", AGENT),
            ("tools/offline_accuracy_compare.py", {"offline"}),
            ("tools/scenario-bench/test/example.test.js", {"scenario"}),
            ("scripts/verify-v1.1-vlm-private.mjs", {"scenario"}),
            ("tools/scenario-bench/src/report-writer.js", {"docs", "scenario"}),
            ("docs/tutorials/05-model-porting/model-porting.md", {"docs"} | AGENT),
            ("data/resource/aiboxresource_bm1688/model_template/yolov8_det.json", {"frontend"} | AGENT),
            ("data/resource/aiboxresource_x86/layout/actions.json", {"x86", "frontend"} | AGENT),
            ("data/resource/aiboxresource_bm1688/i18n/resource.en-US.json", {"frontend"} | AGENT),
            ("data/resource/aiboxresource_cv186x/models/pkg/model.nn", AGENT),
            ("data/resource/aiboxresource_x86/models/pkg/model.onnx", {"x86"} | AGENT),
            ("data/resource/aiboxresource_rknn/models/pkg/model.rknn", {"agent"}),
            ("data/resource/aiboxresource_rknn/model-artifacts/rv1126b/pkg/model.rknn", {"agent"}),
            ("data/resource/aiboxresource_rknn/model-artifacts/LICENSES/AGPL-3.0.txt", {"agent"}),
            ("data/resource/aiboxresource_rknn/model-artifacts/LICENSES/new.txt", {"frontend"} | AGENT),
            ("data/resource/aiboxresource_x86/models/pkg/config.json", {"x86", "frontend"} | AGENT),
            ("data/resource/new/models/pkg/model.onnx", {"frontend"} | AGENT),
            ("src/util/NnBackendConstants.h", {"x86", "format", "cppcheck"} | AGENT),
            ("src/nested/with space\nand newline.h", {"x86", "format", "cppcheck"}),
            ("test/test_video_util.cc", {"x86", "format", "cppcheck"}),
            ("test/watchdog/WatchDogStandaloneTest.cc", {"x86", "format", "cppcheck"}),
            ("cmake/config.cmake", {"x86"}),
            ("cmake/web_frontend.cmake", {"x86", "frontend"}),
            ("3rd/dependency.h", {"x86"}),
            ("prebuild/ffmpeg/x86_64/lib/library.so", {"x86"}),
            ("toolchains/x86.cmake", {"x86"}),
            ("CMakeLists.txt", {"x86"}),
            ("scripts/build_cpu_test.sh", {"x86"}),
            ("scripts/build_cpu_cache.sh", {"x86"}),
            ("tools/test_watchdog_driver.py", {"x86"}),
            ("scripts/static_analysis.sh", {"cppcheck"}),
            ("test/test_static_analysis.py", {"cppcheck"}),
            (".cppcheck-suppressions", {"cppcheck"}),
            (".github/workflows/pr-checks.yml", SUITES),
            (".github/workflows/ci-build-and-test.yml", SUITES),
            ("scripts/pr-validation-scope.py", SUITES),
            ("test/test_x86_workflow.py", SUITES),
            ("new-component/manifest.toml", SUITES),
        ):
            with self.subTest(path=path):
                self.base = self.git("rev-parse", "HEAD")
                self.write(path)
                self.commit()
                self.scope(expected)

    def test_empty_diff_runs_no_suites(self):
        self.scope(set())

    def test_mixed_changes_take_the_union(self):
        for path in ("docs/guide/build.md", "src/web/src/App.vue", "src/app/main.cc", "test/agent/test_agent_workflow.py"):
            self.write(path)
        self.commit()
        self.scope({"docs", "frontend", "x86", "format", "cppcheck"} | AGENT)

    def test_templates_do_not_mask_other_changes(self):
        template = ".github/pull_request_template.md"
        self.write(template)
        self.write("src/app/app_init.cc")
        self.commit()
        self.scope({"x86", "format", "cppcheck"})
        self.base = self.git("rev-parse", "HEAD")
        self.git("rm", template)
        self.commit()
        self.scope(set())

    def test_model_rename_keeps_both_domains(self):
        path = "data/resource/aiboxresource_bm1688/models/pkg/model.nn"
        self.write(path)
        self.base = self.commit()
        self.git("mv", path, "README.md")
        self.commit()
        self.scope({"docs"} | AGENT)

    def test_each_agent_module_and_shared_changes(self):
        for module in sorted((ROOT / "test/agent").glob("test_*.py")):
            with self.subTest(module=module.name):
                self.base = self.git("rev-parse", "HEAD")
                self.write(f"test/agent/{module.name}")
                self.commit()
                rknn = module.stem in ("test_rknn_agent_conversion_workflow", "test_rknn_media_sysroot_lock")
                self.scope({"agent"} if rknn else AGENT)
        for shared in ("tools/agent_workflow.py", "tools/remote_access.py", "unknown.txt"):
            self.base = self.git("rev-parse", "HEAD")
            self.write("tools/rknn/" + Path(shared).name)
            self.write(shared)
            self.commit()
            self.scope(SUITES if shared == "unknown.txt" else AGENT)

    def test_deleted_build_input_requires_compilation(self):
        self.write("src/removed.cc")
        self.base = self.commit()
        self.git("rm", "src/removed.cc")
        self.commit()
        self.scope({"x86"})

    def test_rename_retains_both_domains(self):
        self.write("src/moved.cc")
        self.base = self.commit()
        self.git("mv", "src/moved.cc", "README.md")
        self.commit()
        self.scope({"x86", "docs"})

    def test_base_branch_changes_are_not_part_of_pr_diff(self):
        self.write("README.md")
        head = self.commit()
        self.git("checkout", "--detach", self.base)
        self.write("src/base-only.cc")
        advanced_base = self.commit()
        self.scope({"docs"}, BASE_SHA=advanced_base, HEAD_SHA=head)

    def test_manual_dispatch_runs_all_checks(self):
        self.scope(CHECKS, EVENT_NAME="workflow_dispatch", BASE_SHA="", HEAD_SHA="")

    def test_invalid_or_missing_refs_and_unknown_events_fail(self):
        for env in ({"BASE_SHA": "missing-ref"}, {"HEAD_SHA": "missing-ref"},
                    {"BASE_SHA": ""}, {"HEAD_SHA": ""}, {"EVENT_NAME": "push"}):
            with self.subTest(env=env):
                self.scope(None, **env)

    def test_required_result_only_accepts_verified_success_or_intentional_skip(self):
        states = ("success", "failure", "cancelled", "skipped")
        for scope_result, required, build_result in itertools.product(
                states, ("true", "false", "", "invalid"), states):
            with self.subTest(scope=scope_result, required=required, build=build_result):
                result = subprocess.run(
                    ["bash", "-e", "-o", "pipefail", "-c",
                     step_script("build-and-test", "result")],
                    cwd=self.root, text=True, capture_output=True,
                    env={**os.environ, "SCOPE_RESULT": scope_result,
                         "BUILD_REQUIRED": required, "BUILD_RESULT": build_result},
                )
                allowed = scope_result == "success" and (
                    (required == "true" and build_result == "success")
                    or (required == "false" and build_result == "skipped"))
                self.assertEqual(result.returncode == 0, allowed, result.stdout + result.stderr)

    def test_workflow_always_reports_the_existing_required_check(self):
        for workflow in (WORKFLOW, PR_WORKFLOW):
            triggers = workflow.split("\non:\n", 1)[1].split("\npermissions:\n", 1)[0]
            self.assertRegex(triggers, r"pull_request:\s+branches: \[main\]")
            self.assertIn("workflow_dispatch:", triggers)
            self.assertNotRegex(triggers, r"(?m)^\s+paths(?:-ignore)?:")
        result = job("build-and-test")
        self.assertNotRegex(result, r"(?m)^name:")
        self.assertIn("if: always()", result)
        self.assertIn("needs: [scope, x86-tests]", result)
        for variable, expression in (
            ("SCOPE_RESULT", "needs.scope.result"),
            ("BUILD_REQUIRED", "needs.scope.outputs.required"),
            ("BUILD_RESULT", "needs.x86-tests.result"),
        ):
            self.assertIn(f"{variable}: ${{{{ {expression} }}}}", result)
        self.assertIn("needs: scope", job("x86-tests"))
        self.assertIn("if: needs.scope.outputs.required == 'true'", job("x86-tests"))
        self.assertIn("required: ${{ steps.scope.outputs.x86 }}", job("scope"))
        self.assertIn("fetch-depth: 0", job("scope"))
        self.assertIn("run: python3 -m unittest discover -s test -p 'test_x86_workflow.py'",
                      job("scope"))

    def test_workflows_use_shared_selector_and_guard_expensive_jobs(self):
        audit = job("policy-audit", PR_WORKFLOW)
        for block in (job("scope"), audit):
            self.assertIn("run: python3 scripts/pr-validation-scope.py", block)
        for output in CHECKS - {"x86"}:
            self.assertIn(f"{output}: ${{{{ steps.audit.outputs.{output} }}}}", audit)
        for name, output in (
            ("docs", "docs"), ("frontend-build", "frontend"),
            ("agent-windows-routing", "agent_windows"), ("format-check", "format"),
            ("cppcheck", "cppcheck"),
        ):
            with self.subTest(name=name):
                block = job(name, PR_WORKFLOW)
                self.assertIn("needs: policy-audit", block)
                self.assertIn(f"if: needs.policy-audit.outputs.{output} == 'true'", block)

        validation = job("validation-tools", PR_WORKFLOW)
        self.assertIn("needs: policy-audit", validation)
        for output, command in (
            ("scenario", "npm test"),
            ("offline", "test_offline_accuracy_compare.py"),
            ("agent", "unittest discover -s test/agent"),
        ):
            condition = f"needs.policy-audit.outputs.{output} == 'true'"
            self.assertIn(condition, validation.split("steps:")[0])
            matches = [step for step in steps(validation) if command in step.partition("run:")[2]]
            self.assertEqual(len(matches), 1)
            self.assertIn(f"if: {condition}", matches[0])
            if output == "agent":
                self.assertEqual(shlex.split(matches[0].split("run:", 1)[1], comments=True),
                                 ["python", "-m", "unittest", "discover", "-s", "test/agent", "-p", "test_*.py"])

    def test_static_checks_each_checkout_the_pr_head_once(self):
        for name in ("format-check", "cppcheck"):
            with self.subTest(name=name):
                self.assertEqual(
                    re.findall(r"(?m)^ +ref: (.+)$", job(name, PR_WORKFLOW)),
                    ["${{ github.event.pull_request.head.sha || github.sha }}"],
                )

    def test_format_selection_and_failures(self):
        scripts = self.root / "scripts"
        scripts.mkdir()
        checker = scripts / "format_check.sh"
        shutil.copy2(ROOT / "scripts/format_check.sh", checker)
        formatter = scripts / "formatter"
        formatter.write_text("""#!/bin/bash
if [[ "$1" == --version ]]; then echo 'clang-format version 18.0.0'; exit 0; fi
printf '%s\\0' "${!#}" >> "$CALLS"
exit "${FORMAT_EXIT:-0}"
""")
        formatter.chmod(0o755)
        log = self.root.parent / "calls"

        def check(*args, expected=(), fails=False, **env):
            log.write_bytes(b"")
            result = subprocess.run([checker, "--check", *args], cwd=self.root, capture_output=True,
                                    env=dict(os.environ, CLANG_FORMAT=str(formatter), CALLS=str(log), **env))
            self.assertEqual(result.returncode != 0, fails, result.stdout + result.stderr)
            self.assertEqual(log.read_bytes(), b"".join(os.fsencode(self.root / p) + b"\0" for p in expected))

        check("--staged")
        self.write("old.cc")
        self.write("removed.h")
        self.base = self.commit()
        renamed = "space and\nnewline.cc"
        self.git("mv", "old.cc", renamed)
        self.git("rm", "removed.h")
        for path in ("3rd/foo.cc", "nested/prebuild/foo.h", "node_modules/foo.h", "skip.cpp"):
            self.write(path)
        self.commit()
        self.write("staged.h")
        self.git("add", "staged.h")
        check("--staged", expected=["staged.h"])
        check("--base-ref", self.base, expected=[renamed])
        check("--base-ref", "HEAD")
        check("--base-ref", "missing", fails=True)
        check("--staged", "--base-ref", self.base, fails=True)
        check("--staged", fails=True, GIT_DIR=str(self.root / "missing"))
        check("--staged", expected=["staged.h"], fails=True, FORMAT_EXIT="1")


if __name__ == "__main__":
    unittest.main()
