"""Vectorize unrolled deformable attention in the Swin-T Grounding DINO export.

The export builds the sampling coordinates in 64 branches per layer (four
scales, eight attention heads and two coordinates). Group the branches into
one broadcast over [32, 2, 4, N]. Each scale still uses its original values,
attention weights and bilinear GridSample. No feature points are dropped.
"""
from __future__ import annotations

from collections import Counter
from copy import deepcopy

import numpy as np
import onnx
from onnx import helper, numpy_helper


def require(condition, detail):
    if not condition:
        raise ValueError(f"Unexpected deformable attention graph: {detail}")


def lower_fusion_max(graph):
    """Keep a scalar maximum over all heads, words and image positions.

    AX650 treats an omitted ReduceMax axis as a last-axis reduction. Preserve
    the global maximum by reducing the image axis and then the flattened rows.
    """
    constants = {w.name: w for w in graph.initializer}
    uses = Counter(k for node in graph.node for k in node.input)
    for index, node in enumerate(graph.node):
        if (node.op_type != "ReduceMax" or "/fusion_layers." not in node.name
                or not node.name.endswith("/attn/ReduceMax")
                or any(a.name == "axes" for a in node.attribute)):
            continue
        reshape = graph.node[index + 1]
        require(reshape.op_type == "Reshape" and reshape.input[0] == node.output[0]
                and uses[node.output[0]] == 1
                and numpy_helper.to_array(constants[reshape.input[1]]).tolist() == [1] * 4,
                "expected a broadcast scalar after fusion maximum")
        key = node.name
        dims = np.array([1, 1, 1, -1], dtype=np.int64)
        graph.initializer.append(numpy_helper.from_array(dims, key + "_dimensions"))
        rows, flat = key + "_by_row", key + "_flat"
        replacements = [
            helper.make_node("ReduceMax", [node.input[0]], [rows], axes=[3], keepdims=1, name=rows),
            helper.make_node("Reshape", [rows, key + "_dimensions"], [flat], name=flat),
            helper.make_node("ReduceMax", [flat], list(reshape.output), axes=[3], keepdims=1,
                             name=key + "_all"),
        ]
        del graph.node[index:index + 2]
        for offset, replacement in enumerate(replacements):
            graph.node.insert(index + offset, replacement)
        return
    raise ValueError("Missing fusion maximum in the visual encoder")


def reduce_levels(graph):
    """Sum the four samples within each scale before adding scales.

    The export adds four [8, 32, 4, N] products and then reduces axis 2.
    Reducing each product as soon as it is available leaves just [8, 32, N]
    to carry across scales. All sixteen weights share the original softmax.
    """
    sources = {key: n for n in graph.node for key in n.output}
    uses = Counter(k for n in graph.node for k in n.input)
    constants = {w.name: w for w in graph.initializer}
    after, remove = {}, set()

    def products(key):
        require(uses[key] == 1, "shared level reduction")
        node = sources[key]
        if node.op_type == "Add":
            return products(node.input[0]) + products(node.input[1])
        require(node.op_type == "Mul" and any(
            k in sources and sources[k].op_type == "Reshape"
            and sources[sources[k].input[0]].op_type == "GridSample" for k in node.input
        ), "expected a weighted GridSample")
        return [node]

    for node in graph.node:
        if node.op_type != "ReduceSum" or not node.name.endswith("_attn/ReduceSum"):
            continue
        axes = numpy_helper.to_array(constants[node.input[1]])
        require(axes.tolist() == [-2] and any(a.name == "keepdims" and not a.i for a in node.attribute),
                "point reduction")
        levels = products(node.input[0])
        require(len(levels) == 4, "expected four levels")
        for mul in levels:
            output = mul.output[0]
            mul.output[0] = output + "_points"
            reduction = deepcopy(node)
            reduction.name = mul.name + "_reduce"
            reduction.input[0] = mul.output[0]
            reduction.output[0] = output
            after[mul.name] = reduction
        sources[node.input[0]].output[0] = node.output[0]
        remove.add(node.name)
    ordered = []
    for node in graph.node:
        if node.name not in remove:
            ordered.append(node)
            if node.name in after:
                ordered.append(after[node.name])
    del graph.node[:]
    graph.node.extend(ordered)


def vectorize(model):
    graph = model.graph
    sources = {x: n for n in graph.node for x in n.output}
    values = {v.name: numpy_helper.to_array(v) for v in graph.initializer}
    insert_before, insert_after = {}, {}

    def parent(node, index=0):
        return sources[node.input[index]]

    def const(node, index=1):
        return values[node.input[index]]

    groups = [n for n in graph.node if n.op_type == "Concat" and len(n.input) == 64]
    require(len(groups) in (1, 6), "expected a single layer or six layers")
    for layer, group in enumerate(groups):
        prefix = group.name.rsplit("/", 1)[0] + "/"
        decoder = "cross_attn" in prefix
        length = 960 if decoder else 13312
        offsets = None
        boxes = None
        centers, factors = [], []
        for i, tensor in enumerate(group.input):
            sub = sources[tensor]
            mul = parent(sub)
            add = parent(mul)
            require(sub.op_type == "Sub" and const(sub).item() == 1 and
                    mul.op_type == "Mul" and const(mul).item() == 2 and add.op_type == "Add",
                    "expected coordinates normalized to [-1, 1]")
            if decoder:
                half = parent(add, 1)
                scale = parent(half)
                require(half.op_type == "Mul" and const(half).item() == 0.5 and
                        scale.op_type == "Mul", "decoder scaling")
                div = parent(scale)
                wh = parent(parent(scale, 1))
                xy = parent(parent(add))
                require(wh.op_type == xy.op_type == "Gather" and const(div).item() == 4,
                        "decoder points")
                if boxes is None:
                    boxes = wh.input[0]
                index = (i // 16) * 4 + i % 2
                require(wh.input[0] == boxes == xy.input[0] and const(xy).item() == index and
                        const(wh).item() == index + 2, "box coordinates")
            else:
                div = parent(add, 1)
                centers.append(const(add, 0).reshape(length))
                weight = const(div)
                require(np.all(weight == weight.flat[0]) and weight.flat[0] > 0,
                        "feature map size")
                factors.append(weight.flat[0])
            gather = parent(parent(div))
            require(div.op_type == "Div" and gather.op_type == "Gather" and
                    const(gather).item() == i, "offset layout")
            if offsets is None:
                offsets = parent(gather).input[0]
            require(offsets == parent(gather).input[0], "multiple offset tensors")

        nodes = []
        key = f"grid{layer}_"

        def constant(value, name, dtype=np.int64):
            name = key + name
            graph.initializer.append(numpy_helper.from_array(np.array(value, dtype=dtype), name))
            return name

        def op(kind, inputs, name, **attrs):
            name = key + name
            nodes.append(helper.make_node(kind, inputs, [name], name=name, **attrs))
            return name

        def reshape(x, dims, name):
            return op("Reshape", [x, constant(dims, name + "_dims")], name)

        delta = reshape(offsets, [32, 2, 4, length], "offsets")
        if decoder:
            # The exporter repeats the same box over the four pyramid levels.
            concat = parent(sources[boxes])
            require(concat.op_type == "Concat" and not const(concat).any(), "box padding")
            repeat = parent(concat)
            if repeat.op_type == "Transpose":
                repeat = parent(repeat)
            require(repeat.op_type == "Mul" and np.all(const(repeat) == 1), "reference boxes")
            ref = op("Slice", [boxes, constant([0], "start"), constant([4], "stop"),
                               constant([1], "axis")], "reference")
            ref = op("Transpose", [ref], "ref_chn", perm=[1, 0])
            ref = reshape(ref, [1, 4, 1, length], "reference_boxes")
            xy, wh = key + "xy", key + "wh"
            # Pulsar2's opset-16 parser needs explicit sizes even for equal parts.
            lengths = constant([2, 2], "reference_sizes")
            nodes.append(helper.make_node("Split", [ref, lengths], [xy, wh],
                                          name=prefix + "references", axis=1))
            delta = op("Mul", [delta, constant(0.125, "factor", np.float32)], "scaled")
            delta = op("Mul", [delta, wh], "expanded")
        else:
            centers = np.asarray(centers).reshape(32, 2, 1, length)
            factors = np.asarray(factors).reshape(32, 2)
            require(np.all(centers == centers[0]) and np.all(factors[:, 0] == factors[:, 1]),
                    "non-square scales or mismatched centers")
            xy = constant(centers[:1], "xy", np.float32)
            sizes = constant(factors[:, :1, None, None], "levels", np.float32)
            delta = op("Div", [delta, sizes], "scaled")

        grid = op("Add", [xy, delta], "pixel")
        grid = op("Mul", [grid, constant(2.0, "two", np.float32)], "twice")
        grid = op("Sub", [grid, constant(1.0, "one", np.float32)], "norm")
        grid = op("Transpose", [grid], "all", perm=[0, 2, 3, 1])
        # GridSample treats all spatial coordinates independently. Tile the
        # long query dimension and restore it before the weighted reduction.
        grid = reshape(grid, [32, 4 * (length // 64), 64, 2], "tile")
        levels = [key + f"level{i}" for i in range(4)]
        lengths = constant([8] * len(levels), "level_sizes")
        nodes.append(helper.make_node("Split", [grid, lengths], levels,
                                      name=prefix + "levels", axis=0))
        targets = [n for n in graph.node if n.op_type == "GridSample" and n.name.startswith(prefix)]
        require(len(targets) == 4, "expected four GridSample nodes")
        for node in targets:
            take = parent(parent(node, 1))
            require(take.op_type == "Gather" and parent(parent(take)).name == group.name,
                    "grid source")
            level = int(const(take).item())
            node.input[1] = levels[level]
            original = node.output[0]
            node.output[0] = original + "_tiles"
            shape = constant([8, 32, 4, length], f"output_{level}")
            insert_after[node.name] = [helper.make_node(
                "Reshape", [node.output[0], shape], [original], name=original + "_restore")]
        insert_before[group.name] = nodes

    # Remove only branches that have become unreachable from graph outputs.
    ordered = []
    for node in graph.node:
        ordered.extend(insert_before.get(node.name, []))
        ordered.append(node)
        ordered.extend(insert_after.get(node.name, []))
    used = {v.name for v in graph.output}
    keep = []
    for node in reversed(ordered):
        if not used.isdisjoint(node.output):
            keep.append(node)
            used.update(node.input)
    del graph.node[:]
    graph.node.extend(reversed(keep))
    for weight in list(graph.initializer):
        if weight.name not in used:
            graph.initializer.remove(weight)
    del graph.value_info[:]
    reduce_levels(graph)
    onnx.checker.check_model(model, full_check=True)
    return model
