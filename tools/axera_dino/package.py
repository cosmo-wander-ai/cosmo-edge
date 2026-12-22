"""Package compiled Grounding DINO stages for the AX650N model repository.

The compiled directory contains one <stage>.axmodel file for each stage in
the preparation manifest. Copy the complete published directory as one unit.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import shutil
from tempfile import TemporaryDirectory


def model_config(code, names, text_tokens=256):
    if not re.fullmatch(r"[0-9]{7}", code):
        raise ValueError("Expected a seven-digit model code")
    if (len(names) < 3 or names[0] != "bert" or len(set(names)) != len(names)
            or any(not re.fullmatch(r"[A-Za-z][A-Za-z0-9_-]*", n) for n in names)):
        raise ValueError("Invalid AX stage list")
    files = [name + ".axmodel" for name in names]
    inputs = dict(samples=[1, 3, 800, 800], position_ids=[1, 256],
                  text_self_attention_masks=[1, 256, 256], input_ids=[1, 256],
                  token_type_ids=[1, 256], attention_mask=[1, 256, 256],
                  text_token_mask=[1, 256], proposals=[1, 13294, 4])
    if type(text_tokens) is not int or text_tokens not in (32, 64, 128, 256):
        raise ValueError("Invalid AX DINO text token budget")
    outputs = dict(logits=[1, 900, text_tokens], boxes=[1, 900, 4])

    def descriptors(items):
        return [dict(name=k, shape=shape, data_type=0) for k, shape in items.items()]

    params = dict(input_width=800, input_height=800, is_bgr=False,
                  normalize_mean=[0.485, 0.456, 0.406], normalize_std=[0.229, 0.224, 0.225],
                  text_threshold=0.25, box_threshold=0.30,
                  axera_input_contract="cosmo.axera.input.grounding_dino_swin_t.v1",
                  axera_stages=files)
    model = dict(name="GroundingDinoDetection", file_name=files[0], file_md5="", max_batch=1,
                 inputs=descriptors(inputs), outputs=descriptors(outputs), params=params)
    return dict(model_type="dino", chip_type="AX650N", algorithm_code=code, version="V1.0.0",
                reduce="", models=[model], labels=[])


def package(manifest, compiled, vocab, output, code):
    info = json.loads(manifest.read_bytes())
    if info.get("schema") != "cosmo.axera.dino.v1":
        raise ValueError("Unsupported preparation manifest")
    config = model_config(code, info["stages"], info.get("text_tokens", 256))
    if output.exists():
        raise FileExistsError(output)
    tokens = vocab.read_text(encoding="utf-8").splitlines()
    specials = {0: "[PAD]", 100: "[UNK]", 101: "[CLS]", 102: "[SEP]", 1012: ".", 1029: "?"}
    if len(tokens) != 30522 or any(tokens[i] != token for i, token in specials.items()):
        raise ValueError("Expected BERT base uncased vocabulary")
    files = config["models"][0]["params"]["axera_stages"]
    for filename in files:
        path = compiled / filename
        if not path.is_file() or not path.stat().st_size:
            raise ValueError(f"Missing compiled stage {filename}")
    with TemporaryDirectory(dir=output.parent) as tmp:
        folder = Path(tmp) / "package"
        folder.mkdir(mode=0o700)
        # The model reader requires distinct, single-link files.
        for filename in files:
            shutil.copyfile(compiled / filename, folder / filename)
        shutil.copyfile(vocab, folder / "vocab.txt")
        for filename in ("config.json", "config.default.json"):
            (folder / filename).write_text(json.dumps(config, indent=2) + "\n", encoding="utf-8")
        folder.rename(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("compiled", type=Path)
    parser.add_argument("vocab", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--code", required=True)
    args = parser.parse_args()
    package(args.manifest, args.compiled, args.vocab, args.output, args.code)


if __name__ == "__main__":
    main()
