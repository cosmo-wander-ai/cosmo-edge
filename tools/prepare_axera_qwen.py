#!/usr/bin/env python3
"""Assemble an AX650N Qwen3.5-2B model directory from a verified AXLLM export.

Run against an unpacked AXERA-TECH/Qwen3.5-2B-AX650N package. The runner
must be the loopback-only build. The output is a model directory, not an
engine binary or a substitute for verification of the upstream weights.
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import tempfile


def prepare(source, output, code, hardlink=False):
    cfg = json.loads((source / "config.json").read_bytes())
    if (cfg.get("model_name") != "AXERA-TECH/Qwen3.5-2B"
            or cfg.get("axmodel_num") != 24 or cfg.get("vlm_type") != "Qwen3VL"):
        raise ValueError("Expected an AXLLM Qwen3.5-2B vision package")
    if not re.fullmatch(r"[0-9]{7}", code):
        raise ValueError("Expected a seven-digit model code")
    vision = cfg["filename_image_encoder_axmodel"]
    files = [vision, cfg["url_tokenizer_model"], cfg["post_config_path"],
             cfg["filename_post_axmodel"], cfg["filename_tokens_embed"]]
    files += [cfg["template_filename_axmodel"] % i for i in range(cfg["axmodel_num"])]
    if len(set(files)) != len(files):
        raise ValueError("Repeated AXLLM package component")
    for name in files:
        if not name or Path(name).name != name or name in ("config.json", "config.default.json"):
            raise ValueError("Expected a flat model package")
        path = source / name
        if not path.is_file() or not path.stat().st_size:
            raise ValueError(f"Missing AXLLM component {name}")
    size = [cfg["vision_height"], cfg["vision_width"]]
    if not all(isinstance(x, int) and x > 0 for x in size):
        raise ValueError("Invalid vision encoder dimensions")
    # A continuous stream supplies unique images. Do not retain customer image
    # embeddings in the model directory for each frame.
    cfg.update(model_type="qwen3_5", chip_type="AX650N", algorithm_code=code,
               version="V1.0.0", reduce="", labels=[], vision_cache_dir="",
               models=[dict(name="Qwen3.5-2B", file_name=vision, max_batch=1,
                            inputs=[dict(name="image", shape=[1, 3, *size], data_type=0)],
                            outputs=[dict(name="output", shape=[1, 1], data_type=0)],
                            params={})])
    if output.exists():
        raise FileExistsError(output)
    with tempfile.TemporaryDirectory(dir=output.parent) as staging:
        folder = Path(staging) / "package"
        folder.mkdir(mode=0o700)
        for name in files:
            (os.link if hardlink else shutil.copyfile)(source / name, folder / name)
        for name in ("config.json", "config.default.json"):
            (folder / name).write_text(json.dumps(cfg, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        folder.rename(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--code", default="7000001")
    parser.add_argument("--hardlink", action="store_true",
                        help="Share files with an immutable source on the same disk")
    args = parser.parse_args()
    prepare(args.source, args.output, args.code, args.hardlink)
