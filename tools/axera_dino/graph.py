"""Split the static Grounding DINO Swin-T (800 x 800, opset 16) ONNX graph."""
from __future__ import annotations

import numpy as np
import onnx
from onnx import helper, numpy_helper

from .attention import lower_fusion_max, vectorize
from .proposals import select_seeds, use_proposal_centers


def stage(model, name, inputs, outputs):
    """Cut at named tensors, retaining initializers and the requested input order."""
    graph = model.graph
    info = {v.name: v for v in [*graph.value_info, *graph.input, *graph.output]}
    constants = {w.name: w for w in graph.initializer}
    used = set(outputs)
    nodes = []
    for node in reversed(graph.node):
        if any(v in used and v not in inputs for v in node.output):
            nodes.append(node)
            used.update(v for v in node.input if v)
    missing = used - inputs.keys() - constants.keys() - {k for n in nodes for k in n.output}
    if missing:
        raise ValueError(f"Missing inputs for {name}: {sorted(missing)}")
    rename = {**inputs, **outputs}
    part = helper.make_graph(
        nodes[::-1], name, [info[k] for k in inputs if k in used], [info[k] for k in outputs],
        [w for k, w in constants.items() if k in used])
    for node in part.node:
        for edges in (node.input, node.output):
            for i, edge in enumerate(edges):
                edges[i] = rename.get(edge, edge)
    for tensor in [*part.input, *part.output]:
        tensor.name = rename[tensor.name]
    result = helper.make_model(part, opset_imports=[helper.make_opsetid("", 16)],
                               ir_version=model.ir_version)
    onnx.checker.check_model(result)
    return result


def partition(model):
    graph = model.graph
    inputs = {v.name: v.name for v in graph.input}
    shapes = {v.name: [d.dim_value for d in v.type.tensor_type.shape.dim]
              for v in [*graph.value_info, *graph.input, *graph.output]}
    if (shapes.get("samples") != [1, 3, 800, 800] or shapes.get("logits") != [1, 900, 256]
            or shapes.get("boxes") != [1, 900, 4]
            or not any(s.domain == "" and s.version == 16 for s in model.opset_import)):
        raise ValueError("Expected the fixed-shape 800x800 Swin-T graph at opset 16")
    image = next(n.output[0] for n in graph.node if n.name == "/transformer/Concat_8")
    text = "/feat_map/Add_output_0"
    if shapes[image] != [1, 256, 13294] or shapes[text] != [1, 256, 256]:
        raise ValueError("Incompatible image/text projection shape")
    vision = {image: "image_features"}
    bert = {text: "text_features"}
    yield "bert", stage(model, "bert", inputs, bert)
    yield "vision", stage(model, "vision", inputs, vision)
    yield "cross", stage(model, "cross", {**inputs, **vision, **bert},
                         {"logits": "logits", "boxes": "boxes"})


def vision_layout(model):
    """Move patch normalization to the last dimension required by AX LayerNorm."""
    graph = model.graph
    nodes = {n.name: n for n in graph.node}
    const = {w.name: w for w in graph.initializer}
    norm = "/backbone/backbone.0/patch_embed/norm/"
    first, last = nodes[norm + "ReduceMean"], nodes[norm + "Add_1"]
    root = first.input[0]
    for op in ("ReduceMean", "ReduceMean_1"):
        axes = next(a for a in nodes[norm + op].attribute if a.name == "axes")
        axes.ints[:] = [-1]
    for op in ("Add_1", "Mul"):
        w = const[nodes[norm + op].input[1]]
        if list(w.dims) != [1, 96, 1]:
            raise ValueError("Unexpected Swin-T patch norm shape")
        w.dims[:] = [96]
    first.input[0] = nodes[norm + "Sub"].input[0] = "patch_seq"
    original = last.output[0]
    last.output[0] = "patch_norm"
    ordered = []
    for node in graph.node:
        if node.name == first.name:
            ordered.append(helper.make_node("Transpose", [root], ["patch_seq"],
                                            perm=[0, 2, 1], name="patch_to_seq"))
        ordered.append(node)
        if node.name == last.name:
            ordered.append(helper.make_node("Transpose", ["patch_norm"], [original],
                                            perm=[0, 2, 1], name="patch_to_ncl"))
    del graph.node[:]
    graph.node.extend(ordered)
    onnx.checker.check_model(model, full_check=True)
    return model


def vision_stages(model):
    model = onnx.shape_inference.infer_shapes(model)
    nodes = {n.name: n for n in model.graph.node}
    pyramid = nodes["/transformer/Concat_8"]
    inputs = {"samples": "samples"}
    for i in range(3):
        split = nodes[f"/backbone/backbone.0/layers.{i}/downsample/reduction/MatMul"].output[0]
        outputs = {split: f"vision_{i}"}
        if i:
            outputs[pyramid.input[i - 1]] = f"level_{i - 1}"
        name = f"vision{i}"
        yield name, stage(model, name, inputs, outputs)
        inputs.update(outputs)
    yield "vision3", stage(model, "vision3", inputs, {"image_features": "image_features"})


def bound_masks(model):
    """Avoid letting extreme mask sentinels dominate the activation range."""
    for weight in model.graph.initializer:
        if weight.data_type == onnx.TensorProto.FLOAT and np.prod(weight.dims) == 1:
            data = numpy_helper.to_array(weight)
            if abs(data.item()) >= 50000.0:
                value = np.full_like(data, np.copysign(128., data.item()))
                weight.CopyFrom(numpy_helper.from_array(value, weight.name))
    return model


def encoder_layout(model):
    graph = model.graph
    if [n.op_type for n in graph.node[:3]] != ["ReduceMean", "Sub", "Transpose"]:
        raise ValueError("Unexpected first encoder normalization")
    # The first visual feature tensor is NCL. Keep the rest of the stack NLC.
    graph.node[0].input[0] = graph.node[1].input[0] = "image_features_seq"
    next(a for a in graph.node[0].attribute if a.name == "axes").ints[:] = [-1]
    graph.node[1].output[0] = graph.node[2].output[0]
    del graph.node[2]
    graph.node.insert(0, helper.make_node("Transpose", ["image_features"], ["image_features_seq"],
                                         perm=[0, 2, 1], name="vision_to_seq"))
    return model


def preserve_query_position(model):
    """Keep the seed position in the first deformable attention projection.

    The direct add loses most of the positional contribution when lowered
    for AX650N. Both inputs are [900, 1, 256]. Stack on the singleton axis
    and reduce only that axis to preserve the sum on the device.
    """
    graph = model.graph
    prefix = "/transformer/decoder/"
    name = prefix + "layers.0/Add_4"
    inputs = [prefix + "layers.0/catext_norm/Add_1_output_0",
              prefix + "ref_point_head/layers.1/Add_output_0"]
    idx = next((i for i, node in enumerate(graph.node) if node.name == name), None)
    if idx is None or graph.node[idx].op_type != "Add" or list(graph.node[idx].input) != inputs:
        raise ValueError("Unexpected first decoder position addition")
    add = graph.node[idx]
    graph.initializer.append(numpy_helper.from_array(np.array([1], np.int64), "pos_axis"))
    pair = helper.make_node("Concat", inputs, ["pos_and_text"], name="pos_and_text", axis=1)
    add.CopyFrom(helper.make_node("ReduceSum", ["pos_and_text", "pos_axis"], list(add.output),
                                  name=name + "_reduce", keepdims=1))
    graph.node.insert(idx, pair)
    onnx.checker.check_model(model, full_check=True)
    return model


def decoder_stages(model, proposals):
    model = onnx.shape_inference.infer_shapes(model)
    nodes = {n.name: n for n in model.graph.node}
    inputs = {x.name: x.name for x in model.graph.input}
    outputs = {nodes["/transformer/decoder/Sigmoid"].output[0]: "seed_boxes"}
    seed = stage(model, "seed", inputs, outputs)
    yield "seed", seed_stage(seed, proposals)
    inputs.update(outputs)
    for i in range(6):
        if i < 5:
            feature = nodes[f"/transformer/decoder/layers.{i}/norm3/Add_1"].output[0]
            ref = nodes[f"/transformer/decoder/Sigmoid_{i+1}"].output[0]
            outputs = {feature: f"query_{i}", ref: f"ref_{i}"}
        else:
            outputs = {"logits": "logits", "boxes": "boxes"}
        name = f"decoder{i}"
        yield name, stage(model, name, inputs, outputs)
        inputs.update(outputs)


def seed_stage(model, proposals):
    # Re-cut the live edges after replacing the masked logit expression.
    graph = select_seeds(model, proposals).graph
    return stage(model, graph.name, {x.name: x.name for x in graph.input},
                 {x.name: x.name for x in graph.output})


def cross_stages(model, proposals, split_decoder=True):
    model = onnx.shape_inference.infer_shapes(model)
    graph = model.graph
    nodes = {n.name: n for n in graph.node}
    # Fold the static validity test but keep the coordinates as a shared AX input.
    graph.input.remove(next(x for x in graph.input if x.name == "proposals"))
    graph.initializer.append(numpy_helper.from_array(proposals, "proposals"))
    for w in graph.initializer:
        if "norm" in w.name and list(w.dims) == [1, 1, 256]:
            w.dims[:] = [256]
    bound_masks(model)
    prev = {"image_features": "image_features", "text_features": "text_features"}
    common = {x.name: x.name for x in graph.input if x.name not in prev}
    for i in range(6):
        out = {}
        for prefix, key in (("", "image"), ("text_", "text")):
            end = nodes[f"/transformer/encoder/{prefix}layers.{i}/norm2/Add_1"]
            out[end.output[0]] = f"{key}_{i}"
        name = f"enc{i}"
        part = stage(model, name, {**common, **prev}, out)
        if i == 0:
            encoder_layout(part)
        lower_fusion_max(part.graph)
        yield name, use_proposal_centers(vectorize(part), proposals)
        prev = out
    decoder = stage(model, "decoder", {**common, **prev}, {"logits": "logits", "boxes": "boxes"})
    # Some exports append an empty tensor to fill a dynamic sequence to 256
    # tokens. The fixed graph always has 256 positions.
    constants = {v.name: v for v in decoder.graph.initializer}
    for node in decoder.graph.node:
        if node.op_type == "Concat" and "class_embed" in node.name:
            if len(node.input) != 2 or np.prod(constants[node.input[1]].dims) != 0:
                raise ValueError("Incompatible class embedding")
            decoder.graph.initializer.remove(constants[node.input[1]])
            node.CopyFrom(helper.make_node("Identity", [node.input[0]], list(node.output),
                                           name=node.name))
    vectorize(decoder)
    preserve_query_position(decoder)
    if split_decoder:
        yield from decoder_stages(decoder, proposals)
    else:
        yield "decoder", seed_stage(decoder, proposals)
