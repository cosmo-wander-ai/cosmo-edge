#!/usr/bin/env python3
"""Select PR checks from the complete base-to-head Git diff."""

from fnmatch import fnmatchcase
import os
from pathlib import PurePosixPath
import subprocess


# Several check suites read inputs outside their own directory.
INPUTS = {
    "x86": (
        "CMakeLists.txt", "cmake/*", "toolchains/*", "3rd/*",
        "prebuild/ffmpeg/x86_64/*", "scripts/build_cpu*.sh", "data/resource/aiboxresource_x86/*",
        "tools/test_watchdog_driver.py", "test/watchdog/*", "test/support/*",
        "test/mock/*", "test/catch2/*", "test/cmake/*", "test/*.cmake",
        "test/*.cc", "test/*.cpp", "test/*.h", "test/*.hpp", "test/*.inl",
    ),
    "docs": (
        "docs/*", "package.json", "package-lock.json",
        "scripts/generate-gitee-readme.mjs", "scripts/copy-static-benchmark-assets.mjs",
        "scripts/generate-v1.1-benchmark-pages.mjs",
        "scripts/validate-public-v1.1-multistream-benchmark.mjs",
        "tools/scenario-bench/package-lock.json", "tools/scenario-bench/src/cli.js",
        "tools/scenario-bench/src/step-evaluator.js", "tools/scenario-bench/src/metrics-sampler.js",
        "tools/scenario-bench/src/report-writer.js", "tools/scenario-bench/src/vlm-readiness.js",
        "tools/scenario-bench/src/scenario-package.js", "tools/scenario-bench/src/task-runner.js",
    ),
    "frontend": (
        "src/web/*", "data/resource/*", "cmake/web_frontend.cmake",
        "scripts/build_npm_dependencies.sh",
    ),
    "scenario": ("tools/scenario-bench/*", "scripts/verify-v1.1-vlm-private.mjs"),
    "offline": ("tools/offline_accuracy_compare.py", "test/test_offline_accuracy_compare.py"),
    "agent": (
        "test/agent/*", "tools/agent_workflow.py", "tools/remote_access.py",
        "tools/source_toolchain.py", "tools/check_onnx_model.py", "tools/conversion*.py",
        "tools/model_conversion_workflow.py", "tools/model_package_validation.py",
        "tools/rknn/*", "src/util/NnBackendConstants.h", "data/resource/*",
        "config/rknn/platforms/*", "docs/tutorials/05-model-porting/model-porting.md",
    ),
}
CPPCHECK_INPUTS = (
    ".cppcheck-suppressions", "scripts/static_analysis.sh",
    "tools/cppcheck/*", "test/test_static_analysis.py",
)
# The routing suite also exercises the formatter's Git file selection.
WORKFLOW_TEST_INPUTS = {
    ".github/workflows/ci-build-and-test.yml",
    ".github/workflows/pr-checks.yml",
    "scripts/pr-validation-scope.py",
    "scripts/format_check.sh",
    "test/test_x86_workflow.py",
}
CHECKS = (*INPUTS, "agent_windows", "format", "cppcheck", "workflow_tests")
# Keep unfamiliar .github files on the conservative fallback.
NO_SUITE_INPUTS = {
    ".github/pull_request_template.md",
    ".github/ISSUE_TEMPLATE/benchmark_report.yml",
    ".github/ISSUE_TEMPLATE/bug_report.yml",
    ".github/ISSUE_TEMPLATE/community_task.yml",
    ".github/ISSUE_TEMPLATE/config.yml",
    ".github/ISSUE_TEMPLATE/documentation.yml",
    ".github/ISSUE_TEMPLATE/feature_request.yml",
    ".github/ISSUE_TEMPLATE/model_adapter.yml",
    ".github/ISSUE_TEMPLATE/scenario_template.yml",
    # Exercised by the optional build-contract workflow.
    "scripts/runtime_supervisor.py", "test/test_runtime_supervisor.py",
}

# Match whole path components so adjacent templates and metadata still run the UI tests.
RKNN_ARTIFACTS = (
    "/data/resource/aiboxresource_rknn/models/*/model.rknn",
    "/data/resource/aiboxresource_rknn/model-artifacts/rv1126b/*/model.rknn",
    "/data/resource/aiboxresource_rknn/model-artifacts/LICENSES/AGPL-3.0.txt",
)
MODEL_BINARIES = (
    "/data/resource/aiboxresource_bm1688/models/*/model.nn",
    "/data/resource/aiboxresource_cv186x/models/*/model.nn",
    "/data/resource/aiboxresource_x86/models/*/model.onnx",
)
RKNN_TESTS = {"test/agent/test_rknn_agent_conversion_workflow.py",
              "test/agent/test_rknn_media_sysroot_lock.py"}


def git(*args):
    return subprocess.check_output(["git", *args])


def git_changes(base, head):
    diff = git("diff", "--name-status", "--no-renames", "-z", base, head, "--")
    fields = os.fsdecode(diff).split("\0")
    # --no-renames gives exactly one path per status. Paths may contain whitespace.
    return zip(fields[::2], fields[1::2])


def select_checks(changes):
    """Return the union of checks for (status, path) pairs."""
    checks = set()
    for status, path in changes:
        if path in WORKFLOW_TEST_INPUTS:
            checks.add("workflow_tests")
        if path in NO_SUITE_INPUTS:
            continue
        path_checks = {check for check, patterns in INPUTS.items()
                       if any(fnmatchcase(path, pattern) for pattern in patterns)}
        if "/" not in path and path.endswith(".md"):
            path_checks.add("docs")
        if path.startswith("src/") and not path.startswith("src/web/"):
            path_checks.add("x86")
        analyzer_input = any(fnmatchcase(path, pattern) for pattern in CPPCHECK_INPUTS)
        if analyzer_input:
            path_checks.add("cppcheck")
        # Unknown inputs and workflow edits conservatively run the routed suites.
        if not path_checks:
            path_checks.update(INPUTS)
        if "agent" in path_checks:
            resource = PurePosixPath("/", path)
            rknn_artifact = any(resource.match(pattern) for pattern in RKNN_ARTIFACTS)
            if rknn_artifact or any(resource.match(pattern) for pattern in MODEL_BINARIES):
                path_checks.discard("frontend")
            # Platform JSON is also read by the shared compatibility probe.
            if not (rknn_artifact or path.startswith("tools/rknn/") or path in RKNN_TESTS):
                path_checks.add("agent_windows")
        if status in ("A", "M") and path.endswith((".cc", ".h")):
            if not {"3rd", "prebuild", "node_modules"}.intersection(path.split("/")[:-1]):
                path_checks.add("format")
            if path.startswith(("src/", "test/")):
                path_checks.add("cppcheck")
        checks.update(path_checks)
    return checks


def main():
    event = os.environ["EVENT_NAME"]
    if event == "workflow_dispatch":
        base = ""
        checks = set(CHECKS)
    elif event == "pull_request":
        base_ref, head_ref = os.environ["BASE_SHA"], os.environ["HEAD_SHA"]
        if not base_ref or not head_ref:
            raise SystemExit("Missing PR base or head SHA")
        base_tip, head = (
            git("rev-parse", "--verify", "--end-of-options", f"{ref}^{{commit}}").decode().strip()
            for ref in (base_ref, head_ref)
        )
        base = git("merge-base", base_tip, head).decode().strip()
        checks = select_checks(git_changes(base, head))
    else:
        raise SystemExit(f"Unsupported event: {event}")

    with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as output:
        print(f"base={base}", file=output)
        for check in CHECKS:
            print(f"{check}={str(check in checks).lower()}", file=output)
    print("Checks selected: " + (", ".join(sorted(checks)) or "none"))


if __name__ == "__main__":
    main()
