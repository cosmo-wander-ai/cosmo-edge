"""Prepare staged AX650N Grounding DINO ONNX models and Pulsar2 calibration.

Run with python -m tools.axera_dino.prepare --help. Input files are private
NumPy archives, one frame and prompt per archive, with tensors named exactly
as in the Swin-T ONNX export. The first --calibration-size archives calibrate
the build. Remaining archives are only used for floating-point comparisons.
Mount the output folder as /work in the admitted Pulsar2 build container.
"""
from __future__ import annotations

import argparse
import hashlib
import io
import json
from pathlib import Path
import tarfile
from tempfile import TemporaryDirectory

import numpy as np
import onnx
import onnxruntime as ort

from .graph import bound_masks, cross_stages, partition, vision_layout, vision_stages
from .prompt import bound_inputs, specialize


def digest(path):
    sha = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            sha.update(chunk)
    return sha.hexdigest()


def session(path, threads, optimized=None):
    options = ort.SessionOptions()
    options.intra_op_num_threads = threads
    options.inter_op_num_threads = 1
    if optimized:
        options.graph_optimization_level = ort.GraphOptimizationLevel.ORT_ENABLE_BASIC
        options.optimized_model_filepath = str(optimized)
    return ort.InferenceSession(str(path), options, providers=["CPUExecutionProvider"])


def configuration(names, count):
    inputs = [dict(tensor_name=k, calibration_dataset=f"/work/calib/{k}.tar.gz",
                   calibration_size=count, calibration_format="Numpy") for k in names]
    precision = dict(start_tensor_names=["DEFAULT"], end_tensor_names=["DEFAULT"],
                     data_type="U16", weight_data_type="S8")
    return dict(model_type="ONNX", npu_mode="NPU3", target_hardware="AX650",
                quant=dict(input_configs=inputs, calibration_method="MinMax", precision_analysis=False,
                           layer_configs=[precision], transformer_opt_level=2),
                compiler=dict(check=0),
                onnx_opt=dict(disable_onnx_optimization=False, enable_onnxsim=False))


def write_calibration(path, data, count):
    with tarfile.open(path, "w:gz", compresslevel=1) as archive:
        for i in range(count):
            buffer = io.BytesIO()
            np.save(buffer, data[i], allow_pickle=False)
            info = tarfile.TarInfo(f"{i:04d}.npy")
            info.size = buffer.tell()
            buffer.seek(0)
            archive.addfile(info, buffer)


def emit_models(source, out, scratch, proposals, args):
    basic = scratch / "basic.onnx"
    shaped = scratch / "shaped.onnx"
    runtime = session(source, args.threads, basic)
    del runtime
    onnx.shape_inference.infer_shapes_path(str(basic), str(shaped))
    basic.unlink()
    for tag, model in partition(onnx.load(shaped)):
        onnx.save(model, scratch / f"{tag}.onnx")
        del model
    shaped.unlink()

    bert = bound_masks(onnx.load(scratch / "bert.onnx"))
    yield "bert", bert
    del bert
    vision = vision_layout(onnx.load(scratch / "vision.onnx"))
    if args.single_vision:
        yield "vision", vision
    else:
        yield from vision_stages(vision)
    del vision
    for name, model in cross_stages(onnx.load(scratch / "cross.onnx"), proposals, not args.single_decoder):
        yield name, specialize(model, args.text_tokens)


def score(logits, boxes):
    confidence = 1 / (1 + np.exp(-np.clip(logits[0].max(axis=1), -60, 60)))
    if not np.all(np.isfinite(confidence)) or not np.all(np.isfinite(boxes)):
        raise ValueError("Non-finite Grounding DINO detections")
    idx = int(confidence.argmax())
    return {"detections": int((confidence > 0.30).sum()),
            "max_score": float(confidence[idx]), "top_box": boxes[0, idx].tolist()}


def prepare(args):
    samples = sorted(args.samples.glob("*.npz"))
    count = args.calibration_size or len(samples)
    if not (0 < count <= len(samples)) or args.threads < 1:
        raise ValueError("Expected input archives, positive thread count and a valid calibration size")
    out = args.output
    out.mkdir(mode=0o700, parents=True, exist_ok=False)
    for name in ("onnx", "calib", "configs"):
        (out / name).mkdir(mode=0o700)
    with TemporaryDirectory(dir=out) as temp:
        scratch = Path(temp)
        original = session(args.model, args.threads)
        inputs = [v.name for v in original.get_inputs()]
        if set(inputs) != {"samples", "position_ids", "text_self_attention_masks", "input_ids",
                           "token_type_ids", "attention_mask", "text_token_mask", "proposals"}:
            raise ValueError("Incompatible DINO input signature")
        reference = []
        proposals = None
        for i, file in enumerate(samples):
            with np.load(file, allow_pickle=False) as row:
                feed = {key: row[key] for key in inputs}
            if feed["text_token_mask"][:, args.text_tokens:].any():
                raise ValueError(f"Prompt in {file.name} exceeds {args.text_tokens} tokens")
            if proposals is None:
                proposals = feed["proposals"]
            if not np.array_equal(proposals, feed["proposals"]):
                raise ValueError("Expected fixed proposals for the 800x800 input")
            reference.append(score(*original.run(["logits", "boxes"], feed)))
            for key, x in feed.items():
                np.save(scratch / f"{i}-{key}.npy", x, allow_pickle=False)
        del original
        stages = []
        for name, model in emit_models(args.model, out, scratch, proposals, args):
            model_path = out / "onnx" / f"{name}.onnx"
            onnx.save(model, model_path)
            del model
            stages.append(name)
        last_read = {}
        for name in stages:
            model = onnx.load(out / "onnx" / f"{name}.onnx")
            last_read.update({v.name: name for v in model.graph.input})
            del model
        for name in stages:
            runtime = session(out / "onnx" / f"{name}.onnx", args.threads)
            keys = [x.name for x in runtime.get_inputs()]
            outputs = [x.name for x in runtime.get_outputs()]
            print(name, "inputs", keys, "outputs", outputs, flush=True)
            config = configuration(keys, count)
            # BERT uses all position IDs. Fusion reads only their prefix.
            # Do not accidentally reuse the full-size calibration archive.
            if name == "enc0" and args.text_tokens < 256:
                for i in range(len(samples)):
                    for key in ("position_ids", "text_token_mask", "text_self_attention_masks", "text_features"):
                        path = scratch / f"{i}-{key}.npy"
                        data = np.load(path, allow_pickle=False)
                        np.save(path, bound_inputs(key, data, args.text_tokens), allow_pickle=False)
            for entry in config["quant"]["input_configs"]:
                key = entry["tensor_name"]
                if name != "bert" and args.text_tokens < 256 and key == "position_ids":
                    entry["calibration_dataset"] = "/work/calib/cross_position_ids.tar.gz"
                path = out / "calib" / Path(entry["calibration_dataset"]).name
                if not path.exists():
                    values = [np.load(scratch / f"{i}-{key}.npy", mmap_mode="r")
                              for i in range(count)]
                    write_calibration(path, values, count)
                    del values
            (out / "configs" / f"{name}.json").write_text(json.dumps(config, indent=2) + "\n")
            for i in range(len(samples)):
                feed = {key: np.load(scratch / f"{i}-{key}.npy", mmap_mode="r") for key in keys}
                result = runtime.run(None, feed)
                del feed
                for key in keys:
                    if last_read[key] == name:
                        (scratch / f"{i}-{key}.npy").unlink()
                for key, x in zip(outputs, result):
                    np.save(scratch / f"{i}-{key}.npy", x, allow_pickle=False)
            del runtime
        comparisons = []
        for i, expected in enumerate(reference):
            actual = score(np.load(scratch / f"{i}-logits.npy"), np.load(scratch / f"{i}-boxes.npy"))
            comparisons.append(dict(index=i, calibration=i < count, original=expected, staged=actual))
        manifest = dict(schema="cosmo.axera.dino.v1", source_sha256=digest(args.model),
                        onnx_version=onnx.__version__, onnxruntime_version=ort.__version__,
                        calibration_size=count, text_tokens=args.text_tokens, stages=stages, comparisons=comparisons)
        (out / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
        print(f"Prepared {len(stages)} ONNX stages. Review manifest.json before compiling.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--model", type=Path, required=True)
    parser.add_argument("--samples", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True, help="new private output directory")
    parser.add_argument("--calibration-size", type=int)
    parser.add_argument("--threads", type=int, default=3)
    parser.add_argument("--text-tokens", type=int, choices=(32, 64, 128, 256), default=256,
                        help="fusion token budget including separators; longer prompts are rejected")
    parser.add_argument("--single-vision", action="store_true", help="compile Swin-T as one stage")
    parser.add_argument("--single-decoder", action="store_true", help="compile all decoder layers together")
    prepare(parser.parse_args())


if __name__ == "__main__":
    main()
