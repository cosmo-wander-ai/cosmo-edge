"""Exercise shared PR routing and the x86 required result against Git fixtures."""
import itertools
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import textwrap
import unittest


ROOT = Path(__file__).resolve().parents[1]
WORKFLOW = (ROOT / ".github/workflows/ci-build-and-test.yml").read_text()
PR_WORKFLOW = (ROOT / ".github/workflows/pr-checks.yml").read_text()
SUITES = {"x86", "docs", "frontend", "scenario", "offline", "agent"}
CHECKS = SUITES | {"format", "cppcheck"}


def job(name, workflow=WORKFLOW):
    return re.search(rf"^  {re.escape(name)}:\n(.*?)(?=^  [\w-]+:|\Z)",
                     workflow.split("\njobs:\n", 1)[1], re.MULTILINE | re.DOTALL)[1]


def step_script(job_name, step_id):
    for step in re.split(r"(?m)^      - ", job(job_name)):
        if f"        id: {step_id}\n" in step:
            return textwrap.dedent(step.split("        run: |\n", 1)[1])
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
            ("test/agent/test_agent_workflow.py", {"agent"}),
            ("tools/source_toolchain.py", {"agent"}),
            ("tools/offline_accuracy_compare.py", {"offline"}),
            ("tools/scenario-bench/test/example.test.js", {"scenario"}),
            ("scripts/verify-v1.1-vlm-private.mjs", {"scenario"}),
            ("tools/scenario-bench/src/report-writer.js", {"docs", "scenario"}),
            ("docs/tutorials/05-model-porting/model-porting.md", {"docs", "agent"}),
            ("data/resource/aiboxresource_bm1688/model_template/yolov8_det.json", {"frontend", "agent"}),
            ("data/resource/aiboxresource_x86/layout/actions.json", {"x86", "frontend", "agent"}),
            ("src/util/NnBackendConstants.h", {"x86", "agent", "format", "cppcheck"}),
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
        self.scope({"docs", "frontend", "x86", "format", "cppcheck", "agent"})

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
        triggers = WORKFLOW.split("\non:\n", 1)[1].split("\npermissions:\n", 1)[0]
        self.assertIn("  pull_request:\n    branches: [main]\n", triggers)
        self.assertIn("  workflow_dispatch:\n", triggers)
        self.assertNotRegex(triggers, r"(?m)^\s+paths(?:-ignore)?:")
        self.assertNotRegex(job("build-and-test"), r"(?m)^    name:")
        self.assertIn("    if: always()\n", job("build-and-test"))
        self.assertIn("    needs: [scope, x86-tests]\n", job("build-and-test"))
        for variable, expression in (
            ("SCOPE_RESULT", "needs.scope.result"),
            ("BUILD_REQUIRED", "needs.scope.outputs.required"),
            ("BUILD_RESULT", "needs.x86-tests.result"),
        ):
            self.assertIn(f"          {variable}: ${{{{ {expression} }}}}\n", job("build-and-test"))
        self.assertIn("    needs: scope\n", job("x86-tests"))
        self.assertIn("    if: needs.scope.outputs.required == 'true'\n", job("x86-tests"))
        self.assertIn("      required: ${{ steps.scope.outputs.x86 }}\n", job("scope"))
        self.assertIn("          fetch-depth: 0\n", job("scope"))
        self.assertIn("run: python3 -m unittest discover -s test -p 'test_x86_workflow.py'",
                      job("scope"))

    def test_workflows_use_shared_selector_and_guard_expensive_jobs(self):
        self.assertIn("run: python3 scripts/pr-validation-scope.py", job("scope"))
        self.assertIn("run: python3 scripts/pr-validation-scope.py", job("policy-audit", PR_WORKFLOW))
        self.assertIn("  workflow_dispatch:\n", PR_WORKFLOW.split("\npermissions:", 1)[0])
        for name, output in (
            ("docs", "docs"), ("frontend-build", "frontend"),
            ("agent-windows-routing", "agent"), ("format-check", "format"),
            ("cppcheck", "cppcheck"),
        ):
            with self.subTest(name=name):
                block = job(name, PR_WORKFLOW)
                self.assertIn("    needs: policy-audit\n", block)
                self.assertIn(f"    if: needs.policy-audit.outputs.{output} == 'true'\n", block)
                self.assertIn(f"      {output}: ${{{{ steps.audit.outputs.{output} }}}}",
                              job("policy-audit", PR_WORKFLOW))
        validation = job("validation-tools", PR_WORKFLOW)
        self.assertIn("    needs: policy-audit\n", validation)
        for name, output in (
            ("Test scenario benchmark tooling", "scenario"),
            ("Test offline accuracy comparison", "offline"),
            ("Test agent-assisted workflow safety boundaries", "agent"),
            ("Test measured model-conversion workflow", "agent"),
            ("Test task-scoped interactive remote access", "agent"),
        ):
            self.assertIn(f"- name: {name}\n        if: needs.policy-audit.outputs.{output} == 'true'", validation)

    def test_static_checks_each_checkout_the_pr_head_once(self):
        for name in ("format-check", "cppcheck"):
            with self.subTest(name=name):
                self.assertEqual(
                    re.findall(r"(?m)^          ref: (.+)$", job(name, PR_WORKFLOW)),
                    ["${{ github.event.pull_request.head.sha || github.sha }}"],
                )


if __name__ == "__main__":
    unittest.main()
