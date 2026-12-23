"""Small graph-level checks for the optional AX Grounding DINO converter."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
try:
    import numpy as np
    import onnx
    from onnx import helper, numpy_helper
    from onnx.reference import ReferenceEvaluator
except ModuleNotFoundError:
    onnx = None

if onnx:
    from axera_dino.attention import lower_fusion_max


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


if __name__ == "__main__":
    unittest.main()
