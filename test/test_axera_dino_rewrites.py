"""Small graph-level checks for the optional AX Grounding DINO converter."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
try:
    import numpy as np
    import onnx
    import onnxruntime as ort
    from onnx import helper, numpy_helper
    from onnx.reference import ReferenceEvaluator
except ModuleNotFoundError:
    onnx = None

if onnx:
    from axera_dino.attention import lower_fusion_max
    from axera_dino.graph import preserve_query_position, seed_stage
    from axera_dino.proposals import use_proposal_centers


@unittest.skipUnless(onnx, "requires the ONNX conversion environment")
class FusionMax(unittest.TestCase):
    def model(self):
        prefix = "/transformer/encoder/fusion_layers.0/attn/"
        scores = helper.make_tensor_value_info("scores", onnx.TensorProto.FLOAT, [1, 4, 3, 5])
        result = helper.make_tensor_value_info("centered", onnx.TensorProto.FLOAT, [1, 4, 3, 5])
        dims = numpy_helper.from_array(np.ones(4, dtype=np.int64), "dims")
        nodes = [
            helper.make_node("ReduceMax", ["scores"], ["peak"], name=prefix + "ReduceMax",
                             keepdims=0),
            helper.make_node("Reshape", ["peak", "dims"], ["broadcast"], name=prefix + "Reshape"),
            helper.make_node("Sub", ["scores", "broadcast"], ["centered"], name=prefix + "Sub"),
        ]
        graph = helper.make_graph(nodes, "enc0", [scores], [result], [dims])
        return helper.make_model(graph, opset_imports=[helper.make_opsetid("", 16)])

    def test_preserves_one_maximum_across_heads_and_words(self):
        model = self.model()
        lower_fusion_max(model.graph)
        onnx.checker.check_model(model, full_check=True)
        reductions = [n for n in model.graph.node if n.op_type == "ReduceMax"]
        self.assertEqual(len(reductions), 2)
        for n in reductions:
            self.assertEqual(next(list(a.ints) for a in n.attribute if a.name == "axes"), [3])
        scores = np.arange(-72, -12, dtype=np.float32).reshape(1, 4, 3, 5)
        scores[0, 2, 0, 1] = -1
        result, = ReferenceEvaluator(model).run(None, {"scores": scores})
        np.testing.assert_array_equal(result, scores - scores.max())

    def test_rejects_a_non_scalar_reshape(self):
        model = self.model()
        dims = numpy_helper.from_array(np.array([1, 4, 3, 1], dtype=np.int64), "dims")
        model.graph.initializer[0].CopyFrom(dims)
        with self.assertRaisesRegex(ValueError, "broadcast scalar"):
            lower_fusion_max(model.graph)


@unittest.skipUnless(onnx, "requires the ONNX conversion environment")
class QueryPosition(unittest.TestCase):
    def test_first_attention_retains_every_query_position(self):
        prefix = "/transformer/decoder/"
        inputs = [prefix + "layers.0/catext_norm/Add_1_output_0",
                  prefix + "ref_point_head/layers.1/Add_output_0"]
        shape = [900, 1, 256]
        src = [helper.make_tensor_value_info(x, onnx.TensorProto.FLOAT, shape) for x in inputs]
        out = helper.make_tensor_value_info("sum", onnx.TensorProto.FLOAT, shape)
        add = helper.make_node("Add", inputs, ["sum"], name=prefix + "layers.0/Add_4")
        graph = helper.make_graph([add], "decoder0", src, [out])
        model = helper.make_model(graph, opset_imports=[helper.make_opsetid("", 16)])
        first = np.ones(shape, np.float32)
        second = np.linspace(-0.5, 0.5, num=first.size, dtype=np.float32).reshape(shape)
        preserve_query_position(model)
        self.assertEqual([n.op_type for n in model.graph.node], ["Concat", "ReduceSum"])
        output, = ReferenceEvaluator(model).run(None, dict(zip(inputs, [first, second])))
        np.testing.assert_array_equal(output, first + second)
        with self.assertRaisesRegex(ValueError, "position addition"):
            preserve_query_position(model)


@unittest.skipUnless(onnx, "requires the ONNX conversion environment")
class ProposalPrecision(unittest.TestCase):
    def setUp(self):
        self.proposals = np.full((1, 13294, 4), 0.5, np.float32)
        self.proposals[0, :5, 0] = [0.005, 0.01, 0.035, 0.99, 0.995]
        self.proposals[0, 2, 1:] = [0.232, 0.1, 0.05]

    def test_padded_centers_come_from_the_shared_proposal_input(self):
        shape = [1, 2, 1, 13312]
        centers = np.zeros(shape, np.float32)
        centers[0, :, 0, :13294] = self.proposals[0, :, :2].T
        grid = numpy_helper.from_array(centers, "grid0_xy")
        offset = helper.make_tensor_value_info("offset", onnx.TensorProto.FLOAT, shape)
        output = helper.make_tensor_value_info("grid", onnx.TensorProto.FLOAT, shape)
        node = helper.make_node("Add", ["grid0_xy", "offset"], ["grid"], name="grid0_pixel")
        graph = helper.make_graph([node], "enc0", [offset], [output], [grid])
        model = helper.make_model(graph, opset_imports=[helper.make_opsetid("", 16)])
        use_proposal_centers(model, self.proposals)
        inputs = {"proposals": self.proposals, "offset": np.full(shape, 0.0625, np.float32)}
        result, = ReferenceEvaluator(model).run(None, inputs)
        np.testing.assert_array_equal(result, centers + inputs["offset"])

    def test_invalid_coordinates_saturate_without_a_large_quantization_sentinel(self):
        p = self.proposals
        valid = np.all((p > 0.01) & (p < 0.99), axis=-1, keepdims=True)
        order = [4, 2, 1, 0, 3, 6]
        indices = np.repeat(np.array(order, np.int64)[None, :, None], 4, axis=2)
        constants = {
            "proposals": p, "low": 0.01, "high": 0.99, "sentinel": 1000., "zeros": 0.,
            "valid": valid, "invalid": ~valid, "indices": indices,
            "base": np.where(valid, np.log(p / (1 - p)), 0.),
        }
        weights = [numpy_helper.from_array(np.asarray(v, np.int64 if k == "indices" else np.float32), k)
                   for k, v in constants.items()]

        def op(kind, name, *args, **attrs):
            return helper.make_node(kind, args, [name], name="/transformer/" + name, **attrs)

        nodes = [
            op("Greater", "Greater", "proposals", "low"), op("Less", "Less", "proposals", "high"),
            op("Mul", "Mul_1", "invalid", "sentinel"), op("Mul", "Mul_2", "image_5", "valid"),
            op("Add", "Add_5", "Mul_2", "zeros"), op("Add", "Add_4", "Mul_1", "base"),
            op("Add", "Add_6", "Add_5", "Add_4"),
            op("GatherElements", "GatherElements", "Add_6", "indices", axis=1),
            op("Sigmoid", "decoder/Sigmoid", "GatherElements"),
        ]
        src = helper.make_tensor_value_info("image_5", onnx.TensorProto.FLOAT, list(p.shape))
        dst = helper.make_tensor_value_info("decoder/Sigmoid", onnx.TensorProto.FLOAT, list(indices.shape))
        graph = helper.make_graph(nodes, "seed", [src], [dst], weights)
        model = helper.make_model(graph, opset_imports=[helper.make_opsetid("", 16)])
        data = np.linspace(-1., 1., p.size, dtype=np.float32).reshape(p.shape)
        # The NumPy reference implementation of GatherElements uses choose(),
        # whose number of choices is much smaller than a full DINO pyramid.
        def evaluate(graph, feed):
            opts = ort.SessionOptions()
            opts.intra_op_num_threads = 1
            opts.log_severity_level = 3
            session = ort.InferenceSession(graph.SerializeToString(), opts,
                                           providers=["CPUExecutionProvider"])
            return session.run(None, feed)[0]

        expected = evaluate(model, {"image_5": data})
        fixed = seed_stage(model, p)
        self.assertNotIn("sentinel", {w.name for w in fixed.graph.initializer})
        actual = evaluate(fixed, {"image_5": data, "proposals": p})
        np.testing.assert_allclose(actual, expected, atol=2e-7)
        np.testing.assert_array_equal(actual[0, [0, 2, 3, 4]], np.ones((4, 4)))


if __name__ == "__main__":
    unittest.main()
