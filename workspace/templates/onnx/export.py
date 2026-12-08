"""Build the example hand policy with the author-side onnx package."""

from pathlib import Path

from onnx import TensorProto, checker, helper, save

costs = helper.make_tensor_value_info('costs', TensorProto.FLOAT, [1, 4])
scores = helper.make_tensor_value_info('scores', TensorProto.FLOAT, [1, 4])
negate = helper.make_node('Neg', ['costs'], ['scores'])
graph = helper.make_graph([negate], 'prefer-cheap-cards', [costs], [scores])
model = helper.make_model(graph, opset_imports=[helper.make_opsetid('', 17)], ir_version=9)
checker.check_model(model)
save(model, Path(__file__).with_name('policy.onnx'))
