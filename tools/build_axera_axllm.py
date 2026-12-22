#!/usr/bin/env python3
"""Build a loopback-only AXLLM runner for CosmoEdge on AX650N.

Input: an AXERA-TECH/ax-llm checkout with its bundled submodules present.
Tested source layout: c4cb2e264d0d03cdf186f07b0bd7f4fa3409f151. Use a
native AX650N SDK or provide a Linux ARM64 cross toolchain to CMake. The
original checkout is left unchanged. Run the resulting executable from
the package directory with "axllm serve . --port 18891 --server_timeout_ms
120000". For systemd use the model directory as WorkingDirectory and set
ExecStartPost=/usr/bin/python3 /path/to/axllm_ready.py with TimeoutStartSec=45.
Order the engine After the runner so restored tasks see the loaded model.
This tool never installs software or starts services.
"""
from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile


def prepare_source(source: Path, copy: Path):
    for name in ("SimpleCV", "openai-api.cpp", "tokenizer.axera"):
        if not (source / "third_party" / name / "CMakeLists.txt").is_file():
            raise ValueError(f"Missing AXLLM submodule {name}")
    if copy.resolve().is_relative_to(source.resolve()):
        raise ValueError("Build outside the AXLLM source tree")
    shutil.copytree(source, copy, ignore=shutil.ignore_patterns(".git", "build", "build_*", "*.axmodel"))
    entry = copy / "src/main.cpp"
    text = entry.read_text(encoding="utf-8")
    call = "g_server.run(port);"
    if text.count(call) != 3:
        raise ValueError("Review the AXLLM server entry points for this source revision")
    # Upstream's port-only overload binds on every network interface.
    restricted = ('{ openai_api::ServerOptions opts; opts.host = "127.0.0.1"; '
                  'opts.port = port; g_server.run(opts); }')
    entry.write_text(text.replace(call, restricted), encoding="utf-8")


def build(args):
    sdk = args.sdk.resolve(strict=True)
    for file in ("include/ax_engine_api.h", "lib/libax_engine.so", "lib/libax_interpreter.so",
                 "lib/libax_sys.so"):
        if not (sdk / file).is_file():
            raise ValueError(f"Missing AX650N SDK component {file}")
    if args.jobs < 1:
        raise ValueError("jobs must be positive")
    if args.output.exists():
        raise FileExistsError(args.output)
    with tempfile.TemporaryDirectory(dir=args.output.parent) as temp:
        root = Path(temp)
        source, binary = root / "source", root / "build"
        prepare_source(args.source, source)
        flags = [
            "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_AX650=ON", "-DBUILD_AXCL=OFF",
            "-DTOKENIZER_BUILD_TESTS=OFF", "-DCMAKE_DISABLE_FIND_PACKAGE_OpenCV=ON",
            f"-DBSP_MSP_DIR={sdk}", f"-DCMAKE_EXE_LINKER_FLAGS=-Wl,-rpath-link,{sdk / 'lib'}",
            "-DCMAKE_SKIP_RPATH=ON",
        ]
        if args.toolchain:
            flags.append(f"-DCMAKE_TOOLCHAIN_FILE={args.toolchain.resolve(strict=True)}")
        subprocess.run(["cmake", "-S", source, "-B", binary, *flags], check=True)
        subprocess.run(["cmake", "--build", binary, "--target", "axllm", "--parallel", str(args.jobs)],
                       check=True)
        package = root / "runner"
        package.mkdir(mode=0o700)
        shutil.copy(binary / "axllm", package / "axllm")
        shutil.copyfile(Path(__file__).with_name("axllm_ready.py"), package / "axllm_ready.py")
        shutil.copyfile(source / "LICENSE", package / "LICENSE.axllm")
        package.rename(args.output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--sdk", type=Path, default=Path("/soc"))
    parser.add_argument("--toolchain", type=Path)
    parser.add_argument("--jobs", type=int, default=1)
    build(parser.parse_args())
