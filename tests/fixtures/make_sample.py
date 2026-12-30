"""生成桌面演示用的像素探针。仅用于验证管线，无训练权重。"""
from pathlib import Path
import onnx
from onnx import TensorProto as T, helper as h

# SamplePart 的划痕经 Letterbox 后覆盖 (48, 25)。以该点红通道的暗度作为分数。
graph = h.make_graph([
    h.make_node("Flatten", ["rgb"], ["pixels"]),
    h.make_node("Gather", ["pixels", "index"], ["red"], axis=1),
    h.make_node("Sub", ["one", "red"], ["score"]),
    h.make_node("Concat", ["box", "score"], ["row"], axis=1),
    h.make_node("Reshape", ["row", "shape"], ["output"]),
], "sample_probe", [h.make_tensor_value_info("rgb", T.FLOAT, [1, 3, 64, 64])],
    [h.make_tensor_value_info("output", T.FLOAT, [1, 5, 1])], [
    h.make_tensor("index", T.INT64, [1], [25 * 64 + 48]),
    h.make_tensor("one", T.FLOAT, [1, 1], [1]),
    h.make_tensor("box", T.FLOAT, [1, 4], [48.5, 25.5, 5, 6]),
    h.make_tensor("shape", T.INT64, [3], [1, 5, 1]),
])
model = h.make_model(graph, opset_imports=[h.make_opsetid("", 13)], ir_version=8)
onnx.checker.check_model(model)
onnx.save(model, Path(__file__).with_name("inspection_sample.onnx"))
