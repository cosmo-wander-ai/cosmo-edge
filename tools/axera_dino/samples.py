"""Create Grounding DINO inputs from a JSON array of {image, prompt} pairs.

Paths in the array are relative to the JSON file. Use the matching BERT
uncased tokenizer.json from the source model. The runtime uses its vocab.txt.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

import cv2
import numpy as np
from tokenizers import Tokenizer


def proposals():
    levels = []
    for i, side in enumerate((100, 50, 25, 13)):
        y, x = np.mgrid[:side, :side].astype("float32")
        wh = np.full_like(x, 0.05 * 2 ** i)
        levels.append(np.stack([(x + 0.5) / side, (y + 0.5) / side, wh, wh], -1).reshape(-1, 4))
    return np.concatenate(levels)[None]


def encode(image, prompt, tokenizer):
    prompt = prompt.strip().rstrip(".")
    if not prompt:
        raise ValueError("Missing DINO prompt")
    ids = tokenizer.encode(prompt + ".").ids
    if not 2 < len(ids) <= 256 or ids[0] != 101 or ids[-1] != 102:
        raise ValueError("Expected a full BERT sequence of at most 256 tokens")
    attention = np.eye(256, dtype=bool)[None]
    positions = np.zeros((1, 256), dtype=np.int64)
    tokens = np.zeros_like(positions)
    tokens[0, :len(ids)] = ids
    last = 0
    for i, token in enumerate(ids):
        if token in (101, 102, 1012, 1029):
            if i not in (0, len(ids) - 1):
                attention[0, last + 1:i + 1, last + 1:i + 1] = True
                positions[0, last + 1:i + 1] = np.arange(i - last)
            last = i
    bgr = cv2.imread(str(image))
    if bgr is None:
        raise ValueError("Cannot read calibration image")
    rgb = cv2.resize(bgr, (800, 800), interpolation=cv2.INTER_LINEAR)[:, :, ::-1].astype(np.float32)
    tensor = (rgb / 255.0 - np.float32([0.485, 0.456, 0.406])) / np.float32([0.229, 0.224, 0.225])
    return dict(samples=tensor.transpose(2, 0, 1)[None].copy(), position_ids=positions,
                text_self_attention_masks=attention, input_ids=tokens, token_type_ids=np.zeros_like(tokens),
                attention_mask=attention.copy(), text_token_mask=tokens != 0, proposals=proposals())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pairs", type=Path)
    parser.add_argument("tokenizer", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    tokenizer = Tokenizer.from_file(str(args.tokenizer))
    tokenizer.no_truncation()
    tokenizer.no_padding()
    pairs = json.loads(args.pairs.read_text(encoding="utf-8"))
    if not pairs:
        raise ValueError("No images supplied")
    args.output.mkdir(mode=0o700, parents=True, exist_ok=False)
    for i, pair in enumerate(pairs):
        values = encode(args.pairs.parent / pair["image"], pair["prompt"], tokenizer)
        np.savez(args.output / f"input{i:06d}.npz", **values)


if __name__ == "__main__":
    main()
