"""AX650N model directory tests. These fixtures do not exercise AX hardware."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from axera_dino.package import model_config, package
from axllm_ready import serves_vision
from build_axera_axllm import prepare_source
from prepare_axera_qwen import prepare


class VlmPackages(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.output = self.root / "result"

    def test_axllm_startup_requires_the_configured_vision_model(self):
        row = {"id": "qwen", "capabilities": {"vision": True}}
        self.assertTrue(serves_vision({"data": [row]}, "qwen"))
        self.assertFalse(serves_vision({"data": [row]}, "other"))
        row["capabilities"]["vision"] = False
        self.assertFalse(serves_vision({"data": [row]}, "qwen"))
        self.assertFalse(serves_vision({"data": [{}]}, "qwen"))

    def test_axllm_uses_loopback_without_editing_the_checkout(self):
        source = self.root / "checkout"
        for name in ("SimpleCV", "openai-api.cpp", "tokenizer.axera"):
            folder = source / "third_party" / name
            folder.mkdir(parents=True)
            (folder / "CMakeLists.txt").touch()
        (source / "src").mkdir()
        text = "g_server.run(port);\n" * 3
        (source / "src/main.cpp").write_text(text)
        prepare_source(source, self.output)
        self.assertEqual((source / "src/main.cpp").read_text(), text)
        edited = (self.output / "src/main.cpp").read_text()
        self.assertEqual(edited.count('opts.host = "127.0.0.1"'), 3)
        self.assertNotIn("g_server.run(port)", edited)

    def test_qwen_keeps_runner_fields_and_disables_image_cache(self):
        cfg = dict(model_name="AXERA-TECH/Qwen3.5-2B", axmodel_num=24, vlm_type="Qwen3VL",
                   filename_image_encoder_axmodel="vision.axmodel", url_tokenizer_model="tokens.txt",
                   post_config_path="post.json", filename_post_axmodel="post.axmodel",
                   filename_tokens_embed="embedding.bin", template_filename_axmodel="layer%d.axmodel",
                   vision_height=384, vision_width=384, vision_cache_dir="vision_cache")
        (self.root / "config.json").write_text(json.dumps(cfg))
        files = ["tokens.txt", "post.json", "embedding.bin", "post.axmodel", "vision.axmodel"]
        files.extend(f"layer{i}.axmodel" for i in range(24))
        for file in files[:-1]:
            (self.root / file).write_text(file)
        with self.assertRaisesRegex(ValueError, "Missing AXLLM component"):
            prepare(self.root, self.output, "7000001")
        self.assertFalse(self.output.exists())
        (self.root / files[-1]).write_text(files[-1])
        prepare(self.root, self.output, "7000001")
        model = json.loads((self.output / "config.json").read_bytes())
        self.assertEqual(model["model_type"], "qwen3_5")
        self.assertEqual(model["model_name"], cfg["model_name"])
        self.assertEqual(model["vision_cache_dir"], "")
        self.assertEqual(model["models"][0]["inputs"][0]["shape"], [1, 3, 384, 384])
        self.assertEqual(len(list(self.output.iterdir())), 31)

    def test_dino_compact_sequence_keeps_full_bert_and_visual_inputs(self):
        stages = ["bert", "vision", "enc0", "decoder"]
        default = model_config("5000001", stages)["models"][0]
        self.assertEqual(default["outputs"][0]["shape"], [1, 900, 256])
        for limit in (32, 64, 128):
            model = model_config("5000001", stages, limit)["models"][0]
            self.assertEqual(model["inputs"], default["inputs"])
            self.assertEqual(model["outputs"][0]["shape"], [1, 900, limit])
            self.assertEqual(model["outputs"][1], default["outputs"][1])
        for limit in (0, 7, 257, "32", 32.0):
            with self.assertRaises(ValueError):
                model_config("5000001", stages, limit)

    def test_dino_preserves_stage_and_tensor_order(self):
        stages = ["bert", "vision", "enc0", "decoder"]
        manifest = self.root / "manifest.json"
        manifest.write_text(json.dumps(dict(schema="cosmo.axera.dino.v1", stages=stages)))
        vocab = self.root / "vocab.txt"
        tokens = [f"word{i}" for i in range(30522)]
        tokens[0] = "[PAD]"
        tokens[100:103] = ["[UNK]", "[CLS]", "[SEP]"]
        tokens[1012], tokens[1029] = ".", "?"
        vocab.write_text("\n".join(tokens) + "\n")
        for name in stages:
            (self.root / f"{name}.axmodel").write_text(name)
        package(manifest, self.root, vocab, self.output, "5000001")
        model = json.loads((self.output / "config.default.json").read_bytes())["models"][0]
        self.assertEqual(model["params"]["axera_stages"], [f"{name}.axmodel" for name in stages])
        self.assertEqual([t["name"] for t in model["inputs"]],
                         ["samples", "position_ids", "text_self_attention_masks", "input_ids",
                          "token_type_ids", "attention_mask", "text_token_mask", "proposals"])
        self.assertEqual([t["name"] for t in model["outputs"]], ["logits", "boxes"])
        self.assertEqual((self.output / "decoder.axmodel").stat().st_nlink, 1)
        compact = self.root / "compact"
        manifest.write_text(json.dumps(dict(schema="cosmo.axera.dino.v1", stages=stages, text_tokens=32)))
        package(manifest, self.root, vocab, compact, "5000001")
        reduced = json.loads((compact / "config.json").read_bytes())["models"][0]
        self.assertEqual(reduced["inputs"], model["inputs"])
        self.assertEqual(reduced["outputs"][0]["shape"], [1, 900, 32])
        with self.assertRaises(ValueError):
            model_config("5000001", ["bert", "vision", "../decoder"])
        with self.assertRaises(ValueError):
            model_config("5000001", ["bert", "vision", "vision"])


if __name__ == "__main__":
    unittest.main()
