"""Keep fixed-grid coordinates out of the AX650 weight quantizer."""
from __future__ import annotations

import numpy as np
import onnx
from onnx import helper, numpy_helper


def _op(kind, inputs, name, **attrs):
    return helper.make_node(kind, inputs, [name], name=name, **attrs)


def _input(graph, proposals):
    if (proposals.dtype != np.float32 or proposals.shape != (1, 13294, 4)
            or not np.all((proposals > 0) & (proposals < 1))):
        raise ValueError("Expected normalized 800x800 Swin-T proposals")
    graph.input.append(helper.make_tensor_value_info("proposals", onnx.TensorProto.FLOAT,
                                                      list(proposals.shape)))


def use_proposal_centers(model, proposals):
    """Use the existing proposal buffer for every encoder's sampling grid.

    A constant addend causes Pulsar2 to requantize both the reference grid and
    the learned offsets to eight bits. A shared input keeps both at 16 bits.
    """
    graph = model.graph
    centers = next(w for w in graph.initializer if w.name == "grid0_xy")
    grid = numpy_helper.to_array(centers).reshape(2, -1)
    _input(graph, proposals)
    n = proposals.shape[1]
    if (grid.shape[1] != 13312 or not np.array_equal(grid[:, :n], proposals[0, :, :2].T)
            or grid[:, n:].any()):
        raise ValueError("Unexpected encoder proposal centers or padding")
    graph.initializer.remove(centers)

    def constant(name, values):
        dtype = np.int64 if isinstance(values, list) else np.float32
        graph.initializer.append(numpy_helper.from_array(np.asarray(values, dtype=dtype), name))
        return name

    zeros = constant("grid_zeros", np.zeros([1, 2, grid.shape[1] - n], np.float32))
    sizes = constant("grid_shape", [1, 2, 1, grid.shape[1]])
    nodes = [
        _op("Transpose", ["proposals"], "proposal_ch", perm=[0, 2, 1]),
        _op("Slice", ["proposal_ch", constant("grid_begin", [0]), constant("grid_end", [2]),
                      constant("grid_axis", [1])], "grid_loc"),
        _op("Concat", ["grid_loc", zeros], "grid_pad", axis=2),
        _op("Reshape", ["grid_pad", sizes], "grid0_xy"),
    ]
    index = next(i for i, op in enumerate(graph.node) if op.name == "grid0_pixel")
    for i, node in enumerate(nodes):
        graph.node.insert(index + i, node)
    onnx.checker.check_model(model, full_check=True)
    return model


def select_seeds(model, proposals):
    """Apply the validity mask in box space, retaining the original TopK.

    Invalid proposals used to have a +1000 logit mixed with the real priors.
    That made the quantizer collapse most valid positions into a few bins.
    Subtract the two log probabilities to avoid quantizing the large odds
    near the image border. The sigmoid saturates to one for invalid entries.
    Mask the distance from one so there is no per-box constant bias that
    would force the coordinates back to eight bits in the compiled graph.
    """
    graph = model.graph
    nodes = {n.name: n for n in graph.node}
    values = {w.name: numpy_helper.to_array(w) for w in graph.initializer}
    masked = nodes["/transformer/Add_5"]
    delta = nodes["/transformer/Add_6"]
    gather = nodes["/transformer/GatherElements"]
    sigmoid = nodes["/transformer/decoder/Sigmoid"]
    mask = nodes["/transformer/Mul_2"]
    low, high = (values[nodes["/transformer/" + op].input[1]].item()
                 for op in ("Greater", "Less"))
    if (not np.array_equal(proposals, values["proposals"]) or mask.input[0] != "image_5"
            or masked.input[0] != mask.output[0] or gather.input[0] != delta.output[0]
            or sigmoid.input[0] != gather.output[0]
            or next(a.i for a in gather.attribute if a.name == "axis") != 1
            or values[nodes["/transformer/Mul_1"].input[1]].item() != 1000):
        raise ValueError("Incompatible DINO proposal mask or gather")
    valid = np.all((proposals > low) & (proposals < high), axis=-1, keepdims=True)
    graph.initializer.extend([
        numpy_helper.from_array(valid.astype(np.float32), "valid_"),
        numpy_helper.from_array(np.array(1, np.float32), "prior_one"),
    ])
    masked.CopyFrom(_op("Mul", [mask.input[0], "valid_"], masked.output[0]))
    replacement = [
        _op("Sub", ["prior_one", "proposals"], "remaining"),
        _op("Log", ["proposals"], "prob_pos"),
        _op("Log", ["remaining"], "prob_neg"),
        _op("Sub", ["prob_pos", "prob_neg"], "prior_"),
        _op("Add", [delta.input[0], "prior_"], "shifted_boxes"),
        _op("Sigmoid", ["shifted_boxes"], "normalized_boxes"),
        _op("Sub", ["prior_one", "normalized_boxes"], "to_limit"),
        _op("Mul", ["to_limit", "valid_"], "accepted_boxes"),
        _op("Sub", ["prior_one", "accepted_boxes"], "all_boxes"),
        _op("GatherElements", ["all_boxes", gather.input[1]], sigmoid.output[0], axis=1),
    ]
    index = next(i for i, n in enumerate(graph.node) if n.name == sigmoid.name)
    del graph.node[index]
    for i, node in enumerate(replacement):
        graph.node.insert(index + i, node)
    graph.initializer.remove(next(w for w in graph.initializer if w.name == "proposals"))
    _input(graph, proposals)
    return model
