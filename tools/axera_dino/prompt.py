"""Specialize the Swin-T fusion and decoder graphs for bounded prompts.

BERT continues to consume the original 256-token input. Only the masked
suffix of the cross-modal sequence may be omitted. No visual tokens,
feature channels, attention heads or object queries are removed.
"""
from __future__ import annotations

import numpy as np
import onnx
from onnx import numpy_helper


def specialize(model, limit):
    if limit == 256:
        return model
    graph = model.graph
    axes = {"position_ids": (1,), "text_self_attention_masks": (1, 2),
            "text_token_mask": (1,), "text_features": (1,), "logits": (2,)}
    for tensor in [*graph.input, *graph.output]:
        seq = axes.get(tensor.name, (0,) if tensor.name.startswith("text_") else ())
        for axis in seq:
            dim = tensor.type.tensor_type.shape.dim[axis]
            if dim.dim_value != 256:
                raise ValueError(f"Unexpected token extent in {tensor.name}")
            dim.dim_value = limit

    # A 256 can also be the embedding width. Restrict replacements to
    # the exported self-attention and cross-attention mask constants.
    for weight in graph.initializer:
        shape = tuple(weight.dims)
        if not ((shape == (1, 256) and "/ca_text/" in weight.name)
                or (shape == (4, 256, 256) and "/self_attn/" in weight.name)):
            continue
        values = numpy_helper.to_array(weight)
        if values.any():
            raise ValueError(f"Expected a zero attention mask: {weight.name}")
        new_shape = (1, limit) if len(shape) == 2 else (4, limit, limit)
        weight.CopyFrom(numpy_helper.from_array(np.zeros(new_shape, values.dtype), weight.name))

    constants = {w.name: w for w in graph.initializer}
    for index, node in enumerate(graph.node):
        if node.op_type != "Reshape":
            continue
        shape = numpy_helper.to_array(constants[node.input[1]]).copy()
        dims = tuple(shape)
        if dims in {(256, 256), (256, 4, 64), (256, 1024), (256, 1, 256),
                    (256, 1, 1024), (256, 8, 32)}:
            axis = 0
        elif dims in {(1, 256, 256), (1, 256, 4, 256)} or node.name == "/transformer/encoder/Reshape":
            axis = 1
        elif node.name.endswith(("/ca_text/Reshape_3", "/ca_text/Reshape_4")):
            axis = -1
        else:
            continue
        if shape[axis] != 256:
            raise ValueError(f"Unexpected text reshape: {node.name}")
        shape[axis] = limit
        # Shape constants can be shared with unrelated visual operators.
        node.input[1] = f"shape_prompt_{index}"
        graph.initializer.append(numpy_helper.from_array(shape, node.input[1]))
    used = {key for node in graph.node for key in node.input}
    for weight in list(graph.initializer):
        if weight.name not in used:
            graph.initializer.remove(weight)
    del graph.value_info[:]
    onnx.checker.check_model(model, full_check=True)
    return model


def bound_inputs(key, data, limit):
    if key == "text_self_attention_masks":
        return data[:, :limit, :limit]
    if key in {"text_token_mask", "position_ids", "text_features"}:
        return data[:, :limit]
    return data
