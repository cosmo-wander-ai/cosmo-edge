"""Test PR routing in memory and the Git and required-result boundaries separately."""
import itertools
import os
from pathlib import Path
import re
import runpy
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest


ROOT = Path(__file__).resolve().parents[1]
SELECTOR = ROOT / "scripts/pr-validation-scope.py"
select_checks = runpy.run_path(str(SELECTOR))["select_checks"]
AGENT = {"agent", "agent_windows"}
FALLBACK = {"x86", "docs", "frontend", "scenario", "offline"} | AGENT
SUITES = FALLBACK | {"journey", "push_service", "vlm_eval", "package_profile", "workflow_tests"}
CHECKS = SUITES | {"format", "cppcheck"}


class RoutingTests(unittest.TestCase):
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
            (".github/ISSUE_TEMPLATE/new_form.yml", FALLBACK),
            (".github/release-notes/v1.2.0.zh-CN.md", {"docs"}),
            ("tools/customer_journey.py", {"journey"}),
            ("tools/customer_journey_quick_xlsx.mjs", {"journey"}),
            ("test/customer-journey/quick-suite.json", {"journey"}),
            ("test/customer-journey/CosmoEdge-客户旅程测试用例.xlsx", {"journey"}),
            ("test/push-test-service/server.js", {"push_service"}),
            ("test/push-test-service/public/app.js", {"push_service"}),
            ("tools/vlm_eval/parser.py", {"vlm_eval"}),
            ("tools/vlm_eval/cosmo_vlm_eval.cc", {"vlm_eval", "format"}),
            ("test/test_package_profile.py", {"package_profile"}),
            ("scripts/verify_package_contents.py", {"package_profile"}),
            ("tools/source_toolchain.py", AGENT),
            ("tools/remote_access.py", AGENT),
            ("tools/conversion_workflow_dispatch.py", AGENT),
            ("tools/rknn/agent_conversion_workflow.py", {"agent"}),
            ("config/rknn/platforms/rk3576.json", AGENT),
            ("tools/offline_accuracy_compare.py", {"offline"}),
            ("tools/scenario-bench/test/example.test.js", {"scenario"}),
            ("scripts/verify-v1.1-vlm-private.mjs", {"scenario"}),
            ("tools/scenario-bench/src/report-writer.js", {"scenario"}),
            ("tools/scenario-bench/package-lock.json", {"scenario"}),
            ("docs/benchmarks/scenario-bench/v1.1/release-manifest.json", {"docs"}),
            ("scripts/validate-public-v1.1-multistream-benchmark.mjs", {"docs"}),
            ("docs/tutorials/05-model-porting/model-porting.md", {"docs"}),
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
            ("test/test_x86_workflow.py", {"workflow_tests"}),
            ("scripts/format_check.sh", {"workflow_tests"}),
            (".github/workflows/ci-build-rockchip.yml", FALLBACK),
            ("new-component/manifest.toml", FALLBACK),
        ):
            with self.subTest(path=path):
                self.assertEqual(select_checks([("M", path)]), expected)

    def test_self_checks_follow_additions_deletions_and_mixed_changes(self):
        for status in ("A", "D"):
            with self.subTest(status=status):
                changes = [(status, "scripts/pr-validation-scope.py"), ("M", "src/app/main.cc")]
                self.assertEqual(select_checks(changes), CHECKS)

    def test_mixed_changes_take_the_union(self):
        changes = [("M", "docs/guide/build.md"), ("A", "src/web/src/App.vue"),
                   ("A", "src/app/main.cc"), ("D", "test/agent/test_agent_workflow.py")]
        self.assertEqual(select_checks(changes), {"docs", "frontend", "x86", "format", "cppcheck"} | AGENT)

    def test_independent_tools_keep_their_own_checks_on_mixed_changes(self):
        changes = [("D", "tools/customer_journey_quick.py"), ("A", "tools/vlm_eval/test_parser.py"),
                   ("M", "test/push-test-service/package.json"), ("M", "scripts/format_check.sh")]
        self.assertEqual(select_checks(changes), {"journey", "vlm_eval", "push_service", "workflow_tests"})

    def test_templates_do_not_mask_other_changes(self):
        template = ".github/pull_request_template.md"
        self.assertEqual(select_checks([("M", template), ("A", "src/app/app_init.cc")]),
                         {"x86", "format", "cppcheck"})
        self.assertEqual(select_checks([("D", template)]), set())

    def test_each_agent_module_and_shared_changes(self):
        for module in sorted((ROOT / "test/agent").glob("test_*.py")):
            with self.subTest(module=module.name):
                rknn = module.stem in ("test_rknn_agent_conversion_workflow", "test_rknn_media_sysroot_lock")
                self.assertEqual(select_checks([("M", f"test/agent/{module.name}")]),
                                 {"agent"} if rknn else AGENT)
        for shared in ("tools/agent_workflow.py", "tools/remote_access.py", "unknown.txt"):
            with self.subTest(shared=shared):
                changes = [("M", "tools/rknn/" + Path(shared).name), ("M", shared)]
                self.assertEqual(select_checks(changes), FALLBACK if shared == "unknown.txt" else AGENT)


class GitScopeTests(unittest.TestCase):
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
            [sys.executable, str(SELECTOR)],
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

    def test_empty_diff_runs_no_suites(self):
        self.scope(set())

    def test_model_rename_keeps_both_domains(self):
        path = "data/resource/aiboxresource_bm1688/models/pkg/model.nn"
        self.write(path)
        self.base = self.commit()
        self.git("mv", path, "README.md")
        self.commit()
        self.scope({"docs"} | AGENT)

    def test_deleted_build_input_requires_compilation(self):
        path = "src/removed name\nwith newline.cc"
        self.write(path)
        self.base = self.commit()
        self.git("rm", path)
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


class RequiredResultTests(unittest.TestCase):
    def test_required_result_only_accepts_verified_success_or_intentional_skip(self):
        # Exercise the actual shell code without requiring a checkout in the reporting job.
        workflow = (ROOT / ".github/workflows/pr-checks.yml").read_text()
        # Stop at the next YAML key and allow blank lines within the shell block.
        step = re.search(r"(?m)^ +id: +result *$[\s\S]*?^( +)run: *\|[-+]? *\n"
                         r"((?:(?:\1 +.*)?\n)+)", workflow)
        self.assertIsNotNone(step, "Missing x86 result script")
        script = textwrap.dedent(step[2])
        states = ("success", "failure", "cancelled", "skipped")
        for scope_result, required, build_result in itertools.product(
                states, ("true", "false", "", "invalid"), states):
            with self.subTest(scope=scope_result, required=required, build=build_result):
                result = subprocess.run(
                    ["bash", "-e", "-o", "pipefail", "-c", script],
                    text=True, capture_output=True,
                    env={**os.environ, "SCOPE_RESULT": scope_result,
                         "BUILD_REQUIRED": required, "BUILD_RESULT": build_result},
                )
                allowed = scope_result == "success" and (
                    (required == "true" and build_result == "success")
                    or (required == "false" and build_result == "skipped"))
                self.assertEqual(result.returncode == 0, allowed, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
