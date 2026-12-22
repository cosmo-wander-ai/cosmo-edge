#!/usr/bin/env python3
"""Declare the two AXERA NV12 byte planes as UINT8 and remove redundant casts.

Equivalent for actual NV12 byte samples, including source graphs fed the byte
values as FLOAT. Callers give the rewritten graph UINT8 planes.
"""

from __future__ import annotations

import argparse
from collections import defaultdict
import os
from pathlib import Path
import tempfile

import onnx
from onnx import AttributeProto, TensorProto


LAYOUT_OPS = frozenset({
    "Slice", "Reshape", "Transpose", "Squeeze", "Unsqueeze", "Split", "Gather", "Identity",
})


def find_byte_prefix(
    graph: onnx.GraphProto, plane_names: tuple[str, str],
) -> tuple[set[str], dict[str, str], set[int]]:
    consumers = defaultdict(list)
    for index, node in enumerate(graph.node):
        for input_index, name in enumerate(node.input):
            consumers[name].append((index, input_index))

    model_outputs = {value.name for value in graph.output}
    prefix = set()
    aliases = {}
    removable_casts = set()
    pending = list(plane_names)
    while pending:
        value = pending.pop()
        if value in prefix:
            continue
        if value in model_outputs:
            raise ValueError(f"plane layout tensor {value!r} is a graph output")
        if not consumers[value]:
            raise ValueError(f"plane layout tensor {value!r} has no path to a UINT8 Cast")
        prefix.add(value)
        for index, input_index in consumers[value]:
            node = graph.node[index]
            if node.domain or getattr(node, "overload", "") or input_index != 0:
                raise ValueError(f"unsupported use of plane layout tensor {value!r} by {node.op_type}")
            if node.op_type in LAYOUT_OPS:
                pending.extend(node.output)
                continue
            if node.op_type == "Cast" and any(
                attribute.name == "to" and attribute.type == AttributeProto.INT
                and attribute.i == TensorProto.UINT8
                for attribute in node.attribute
            ):
                output, = node.output
                if output in model_outputs:
                    raise ValueError(f"redundant Cast output {output!r} is a graph output")
                aliases[output] = value
                removable_casts.add(index)
                continue
            raise ValueError(f"{node.op_type} consumes plane layout tensor {value!r} before its UINT8 Cast")
    return prefix, aliases, removable_casts


def optimize(model: onnx.ModelProto, plane_names: tuple[str, str]) -> tuple[onnx.ModelProto, int]:
    """Return a copy with only the verified byte-plane prefix and its edges changed."""
    onnx.checker.check_model(model)
    result = onnx.ModelProto()
    result.CopyFrom(model)
    graph = result.graph
    if len(plane_names) != 2 or len(set(plane_names)) != 2 or any(not name for name in plane_names):
        raise ValueError("specify two distinct nonempty NV12 plane input names")
    if model.training_info or any(
        attribute.type in (AttributeProto.GRAPH, AttributeProto.GRAPHS)
        for node in graph.node
        for attribute in node.attribute
    ):
        raise ValueError("training graphs and nested graph captures are unsupported")
    if any(
        not function.domain and function.name in (LAYOUT_OPS | {"Cast"})
        for function in model.functions
    ):
        raise ValueError("model-local overrides of standard layout operators are unsupported")

    inputs = {value.name: value for value in graph.input}
    initializers = {value.name for value in graph.initializer}
    initializers.update(value.values.name for value in graph.sparse_initializer)
    for name in plane_names:
        if name not in inputs or name in initializers:
            raise ValueError(f"NV12 plane {name!r} must be a graph input without an initializer")
        if inputs[name].type.tensor_type.elem_type != TensorProto.FLOAT:
            raise ValueError(f"NV12 plane {name!r} must be declared as a FLOAT tensor")

    prefix, aliases, removable_casts = find_byte_prefix(graph, plane_names)
    affected = prefix | aliases.keys()
    for annotation in graph.quantization_annotation:
        if annotation.tensor_name in affected or any(
            entry.value in affected for entry in annotation.quant_parameter_tensor_names
        ):
            raise ValueError("a quantization annotation references an affected tensor")

    for name in plane_names:
        inputs[name].type.tensor_type.elem_type = TensorProto.UINT8
    for index, node in enumerate(graph.node):
        if index not in removable_casts:
            for input_index, name in enumerate(node.input):
                if name in aliases:
                    node.input[input_index] = aliases[name]
    for index in sorted(removable_casts, reverse=True):
        del graph.node[index]

    # Keep pre-existing shape and symbolic dimension metadata on surviving tensors.
    for index in range(len(graph.value_info) - 1, -1, -1):
        value = graph.value_info[index]
        if value.name in aliases:
            del graph.value_info[index]
        elif value.name in prefix:
            value.type.tensor_type.elem_type = TensorProto.UINT8
    inferred = onnx.shape_inference.infer_shapes(result, check_type=True, strict_mode=True)
    declarations = {value.name: value for value in graph.value_info}
    for value in inferred.graph.value_info:
        if value.name not in prefix:
            continue
        if value.type.tensor_type.elem_type != TensorProto.UINT8:
            raise ValueError(f"expected UINT8 after inference on layout tensor {value.name!r}")
        if value.name in declarations:
            declarations[value.name].CopyFrom(value)
        else:
            graph.value_info.add().CopyFrom(value)
    onnx.checker.check_model(result)
    return result, len(removable_casts)


def main() -> None:
    parser = argparse.ArgumentParser(
        description=__doc__,
        epilog="Example: python tools/optimize_axera_nv12_onnx.py input.onnx output.onnx "
               "--y-input camera_y --uv-input camera_uv",
    )
    parser.add_argument("source", type=Path, help="source ONNX with FLOAT-declared byte plane inputs")
    parser.add_argument("destination", type=Path, help="output ONNX")
    parser.add_argument("--y-input", default="prep_y_plane", help="NV12 luma input name")
    parser.add_argument("--uv-input", default="prep_uv_plane", help="NV12 interleaved chroma input name")
    args = parser.parse_args()
    if args.source.resolve() == args.destination.resolve():
        parser.error("source and destination must be different")

    try:
        result, removed = optimize(onnx.load(args.source), (args.y_input, args.uv_input))
        with tempfile.NamedTemporaryFile(dir=args.destination.parent, suffix=".onnx", delete=False) as temp:
            temporary = Path(temp.name)
        try:
            onnx.save_model(result, temporary)
            os.replace(temporary, args.destination)
        finally:
            temporary.unlink(missing_ok=True)
    except (ValueError, OSError, onnx.checker.ValidationError, onnx.shape_inference.InferenceError) as exc:
        parser.exit(1, f"{parser.prog}: {exc}\n")
    print(f"Wrote {args.destination} with UINT8 plane inputs and {removed} redundant Cast nodes removed.")


if __name__ == "__main__":
    main()
