#!/usr/bin/env python3
"""Combine eight verified standalone model directories into two four-size presets.

Run against private, chip-specific inputs. The output is a resource overlay, not
a source tree. Only the model directories and explicitly supplied scenes are read.
"""

from __future__ import annotations

import argparse
import copy
import hashlib
import json
import shutil
from pathlib import Path


SIZES = ((1280, 736), (960, 544), (768, 448), (640, 384))
DEFAULT = (960, 544)
FAMILIES = {
    "7221": ("Behavior", "yolo26_person_attributes", "V2.2.0"),
    "7222": ("FireSmoke", "yolo26_det", "V2.0.0"),
}


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write_json(path: Path, value: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def local_file(directory: Path, name: str) -> Path:
    path = directory / name
    if Path(name).name != name or not path.is_file() or path.is_symlink():
        raise ValueError(f"Missing or unsafe model file: {name}")
    return path


def fixed_model(source: Path, chip: str, code: str, model_type: str) -> tuple[Path, dict]:
    matches = list((source / "models").glob(f"prod_*_{code}_*/config.json"))
    if len(matches) != 1:
        raise ValueError(f"Expected a single source model for {code}")
    directory = matches[0].parent
    doc = json.loads(local_file(directory, "config.json").read_text(encoding="utf-8"))
    if (str(doc["algorithm_code"]) != code or doc["chip_type"].lower() != chip
            or doc["model_type"] != model_type or len(doc["models"]) != 1):
        raise ValueError(f"Wrong source identity for {code}")
    model = doc["models"][0]
    if (model.get("max_batch", 1) != 1 or len(model["inputs"]) != 1 or len(model["outputs"]) != 1
            or {"input_sizes", "input_variants"}.intersection(model["params"])):
        raise ValueError(f"Expected fixed single-input, single-output detector for {code}")
    return directory, doc


def combine_family(source: Path, output: Path, chip: str, prefix: str) -> None:
    name, model_type, version = FAMILIES[prefix]
    code = prefix + "002"
    suffix = ".rknn" if chip.startswith("rk") else ".nn"
    directory, config = fixed_model(source, chip, code, model_type)
    target = output / "models" / f"prod_{chip.upper()}_{code}_{name}_{version}"
    target.mkdir(parents=True, exist_ok=False)
    detector = config["models"][0]
    secondary = config["secondary_classifier"]
    verifier = local_file(directory, secondary["model_file"])
    verifier_config = json.loads(local_file(directory, secondary["config_file"]).read_text(encoding="utf-8"))
    verifier_hash = sha256(verifier)
    variants = []
    for index, (width, height) in enumerate(SIZES, 1):
        slot = prefix + f"{index:03}"
        root, fixed = fixed_model(source, chip, slot, model_type)
        model = fixed["models"][0]
        stage2 = fixed["secondary_classifier"]
        if (fixed["version"] != version or fixed["labels"] != config["labels"]
                or fixed.get("attributes") != config.get("attributes")
                or model["inputs"][0]["shape"] != [1, 3, height, width]):
            raise ValueError(f"Unexpected size, labels or version for {slot}")
        if sha256(local_file(root, stage2["model_file"])) != verifier_hash:
            raise ValueError(f"Incompatible secondary weights for {slot}")
        verifier_doc = json.loads(local_file(root, stage2["config_file"]).read_text(encoding="utf-8"))
        if verifier_doc["models"] != verifier_config["models"] or verifier_doc["labels"] != verifier_config["labels"]:
            raise ValueError(f"Incompatible secondary configuration for {slot}")
        for params, common, exceptions in (
            (model["params"], detector["params"], {"input_size"}),
            (stage2, secondary, {"blend_mode", "blend_weights", "config_file", "model_file"}),
        ):
            if any(params.get(k) != common.get(k) for k in (params.keys() | common.keys()) - exceptions):
                raise ValueError(f"Unrepresentable per-size settings for {slot}")
        # Keep the standard primary filename for the default weight in existing package manifests.
        filename = ("model" if (width, height) == DEFAULT else f"model_{width}x{height}") + suffix
        weight = local_file(root, model.get("file_name") or "model" + suffix)
        shutil.copyfile(weight, target / filename)
        variants.append({
            "input_size": [height, width],
            "file_name": filename,
            "sha256": sha256(weight),
            "output_shape": model["outputs"][0]["shape"],
            "blend_mode": stage2["blend_mode"],
            "blend_weights": stage2["blend_weights"],
        })
    detector.update(name=name, description=f"{name} {version}", file_name="model" + suffix)
    detector.pop("file_md5", None)
    detector["params"].update(input_size=list(reversed(DEFAULT)), input_variants=variants)
    if model_type == "yolo26_person_attributes" and "attributes" not in config:
        config["attributes"] = [label["name"] for label in verifier_config["labels"]]
    verifier_config.update(algorithm_code=code, version=version, chip_type=chip.upper())
    classifier = verifier_config["models"][0]
    classifier["params"]["input_size"] = classifier["inputs"][0]["shape"][2:]
    write_json(target / "secondary_config.cfg", verifier_config)
    secondary.update(config_file="secondary_config.cfg",
                     model_file="secondary.rknn" if suffix == ".rknn" else "secondary.cenn",
                     model_sha256=verifier_hash, config_sha256=sha256(target / "secondary_config.cfg"))
    shutil.copyfile(verifier, target / secondary["model_file"])
    write_json(target / "config.json", config)


def migrate_scene(scene: dict) -> dict:
    """Preserve each legacy detector's own size, including saved scene versions."""
    scene = copy.deepcopy(scene)
    bindings = {
        prefix + f"{index:03}": (prefix + "002", name, f"{width}x{height}")
        for prefix, (name, _, _) in FAMILIES.items()
        for index, (width, height) in enumerate(SIZES, 1)
    }

    def update_labels(value):
        if isinstance(value, list):
            for child in value:
                update_labels(child)
        elif isinstance(value, dict):
            old = str(value.get("atomicCode", ""))
            if old in bindings:
                code, name, _ = bindings[old]
                value["atomicCode"] = code
                if "atomicName" in value:
                    value["atomicName"] = name
            for child in value.values():
                update_labels(child)

    for version in [scene, *scene.get("configVersionList", [])]:
        for field in ("algorithmProcessdata", "atomicList"):
            if not version.get(field):
                continue
            encoded = isinstance(version[field], str)
            rows = json.loads(version[field]) if encoded else version[field]
            if field == "algorithmProcessdata":
                for node in rows:
                    params = node.get("configObject", {}).get("params", [])
                    for param in list(params):
                        old = str(param.get("value"))
                        if param.get("key") != "atomicCode" or old not in bindings:
                            continue
                        param["value"], _, size = bindings[old]
                        if not any(p.get("key") == "inputSize" for p in params):
                            params.append({"key": "inputSize", "value": size})
            update_labels(rows)
            version[field] = json.dumps(rows, ensure_ascii=False, separators=(",", ":")) if encoded else rows
    return scene


def prepare(source: Path, output: Path, chip: str) -> None:
    if output.exists():
        raise ValueError("Use a new output directory")
    for prefix in FAMILIES:
        combine_family(source, output, chip, prefix)
    for path in (source / "algorithm").glob("*.json"):
        scene = json.loads(path.read_text(encoding="utf-8"))
        if str(scene.get("algorithmCode")) in {"10", "11"}:
            migrated = migrate_scene(scene)
            for subdir in ("algorithm", "algorithm_template"):
                write_json(output / subdir / path.name, migrated)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--chip", required=True, choices=["bm1688", "cv186x", "rk3576", "rk3588"])
    args = parser.parse_args()
    prepare(args.source, args.output, args.chip)
