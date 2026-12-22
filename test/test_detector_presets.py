"""Exercise four-size resource assembly without distributing private weights."""

import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "scripts"))

import prepare_detector_presets as presets  # noqa: E402
import verify_package_contents as audit  # noqa: E402
from rknn import stage_platform_resources as staging  # noqa: E402


class DetectorPresetTests(unittest.TestCase):
    def make_models(self, source, chip):
        suffix = ".rknn" if chip.startswith("rk") else ".nn"
        for prefix, (_, kind, version) in presets.FAMILIES.items():
            for i, (w, h) in enumerate(presets.SIZES, 1):
                code = prefix + f"{i:03}"
                folder = source / "models" / f"prod_{chip.upper()}_{code}_test_{version}"
                mode = ("linear" if i == 1 else "logit") if prefix == "7221" else "geometric"
                shape = [1, 600, 13] if prefix == "7221" else [1, 6, (h // 32) * (w // 32) * 21]
                doc = {
                    "algorithm_code": code, "chip_type": chip.upper(), "version": version,
                    "model_type": kind, "labels": [],
                    "models": [{"inputs": [{"shape": [1, 3, h, w]}], "outputs": [{"shape": shape}],
                                "params": {"input_size": [w, h]}}],
                    "secondary_classifier": {"model_file": "verify.bin", "config_file": "verify.cfg",
                                             "blend_mode": mode, "blend_weights": {"x": 0.75}},
                }
                presets.write_json(folder / "config.json", doc)
                presets.write_json(folder / "verify.cfg", {
                    "labels": [{"name": "smoking"}],
                    "models": [{"inputs": [{"shape": [1, 3, 384, 256]}], "params": {}}],
                })
                (folder / ("model" + suffix)).write_bytes(code.encode())
                (folder / "verify.bin").write_bytes(prefix.encode())

    def test_chip_specific_presets_and_all_asset_hashes(self):
        for chip in ("bm1688", "cv186x", "rk3576", "rk3588"):
            with self.subTest(chip=chip), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                self.make_models(root, chip)
                presets.write_json(root / "algorithm/10_fire.json", {
                    "algorithmCode": 10,
                    "algorithmProcessdata": [{"configObject": {"params": [
                        {"key": "atomicCode", "value": "7222002"}]}}],
                })
                out = root / "resource"
                presets.prepare(root, out, chip)
                scene = (out / "algorithm/10_fire.json").read_bytes()
                self.assertEqual(scene, (out / "algorithm_template/10_fire.json").read_bytes())
                self.assertIn(b"960x544", scene)
                configs = sorted((out / "models").glob("*/config.json"))
                self.assertEqual(len(configs), 2)
                for path in configs:
                    doc = json.loads(path.read_text())
                    model = doc["models"][0]
                    self.assertEqual(model["params"]["input_size"], [544, 960])
                    slots = model["params"]["input_variants"]
                    self.assertEqual([v["input_size"] for v in slots],
                                     [[736, 1280], [544, 960], [448, 768], [384, 640]])
                    if doc["model_type"] == "yolo26_person_attributes":
                        self.assertEqual([v["blend_mode"] for v in slots],
                                         ["linear", "logit", "logit", "logit"])
                    if chip.startswith("rk"):
                        self.assertEqual(len(staging.detector_files(doc)), 6)
                contents = {p.relative_to(root).as_posix(): p.read_bytes()
                            for p in out.rglob("*") if p.is_file()}
                audit.verify_detector_variants(contents, chip)
                for asset in contents:
                    if asset.startswith("resource/models/") and not asset.endswith("/config.json"):
                        with self.assertRaises(audit.PackageAuditError):
                            audit.verify_detector_variants({**contents, asset: b"changed"}, chip)

    def test_migration_preserves_size_and_stored_versions(self):
        def workflow(code):
            return json.dumps([{"configObject": {"params": [{"key": "atomicCode", "value": code}]}}])

        scene = {"algorithmProcessdata": workflow("7221004"), "configVersionList": [
            {"algorithmProcessdata": workflow("7222001")}, {"algorithmProcessdata": workflow("1001003")}]}
        migrated = presets.migrate_scene(scene)
        for version, code, size in [(migrated, "7221002", "640x384"),
                                    (migrated["configVersionList"][0], "7222002", "1280x736")]:
            params = json.loads(version["algorithmProcessdata"])[0]["configObject"]["params"]
            self.assertEqual({p["key"]: p["value"] for p in params}, {"atomicCode": code, "inputSize": size})
        self.assertEqual(presets.migrate_scene(migrated), migrated)
        self.assertEqual(json.loads(migrated["configVersionList"][1]["algorithmProcessdata"]),
                         json.loads(workflow("1001003")))
