"""Fit a four-slot linear imitation policy from live PUBLIC observations and export a submission."""
import argparse
import json
from pathlib import Path
import shutil
import sys

import numpy as np
from onnx import TensorProto, checker, helper, numpy_helper, save
import onnxruntime as ort

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))
from referee import packages
from workspace.training import VectorPublicEnv
from workspace.sdk.cr_benchmark import legal_cells, play, wait


def example(obs):
    mask = obs["action_mask"]
    costs = [mask["placement_masks"].get(str(i), {}).get("effective_cost", 0) for i in range(4)]
    options = [(costs[i], i, next(legal_cells(obs, i), None)) for i in range(4)]
    legal = [opt for opt in options if opt[2] is not None]
    if not legal:
        return costs, None, wait()
    _, slot, cell = min(legal)
    return costs, slot, play(slot, *cell)


def train(output, steps, workers):
    if steps < 1 or workers < 1:
        raise ValueError("steps and workers must be positive")
    features, labels = [], []
    with VectorPublicEnv(workers) as env:
        openings = [("p01", "p02", 10001 + i) for i in range(workers)]
        views = env.reset(openings)
        for _ in range(steps):
            actions = []
            for pair in views:
                seats = []
                for obs in pair:
                    costs, target, action = example(obs)
                    if target is not None:
                        features.append([*costs, 1])
                        labels.append(np.eye(4)[target])
                    seats.append(action)
                actions.append(seats)
            transitions = env.step(actions)
            views = [pair if result is None else env.reset_at(i, *openings[i])
                     for i, (pair, result) in enumerate(transitions)]
    if not features:
        raise ValueError("no legal plays sampled; increase --steps")
    x, y = np.asarray(features), np.asarray(labels)
    params = np.linalg.lstsq(x, y, rcond=None)[0].astype(np.float32)
    node = helper.make_node("Gemm", ["costs", "W", "b"], ["scores"])
    def tensor(name):
        return helper.make_tensor_value_info(name, TensorProto.FLOAT, [1, 4])

    graph = helper.make_graph([node], "hand-imitation", [tensor("costs")], [tensor("scores")],
                              [numpy_helper.from_array(params[:4], "W"), numpy_helper.from_array(params[4], "b")])
    model = helper.make_model(graph, opset_imports=[helper.make_opsetid("", 17)], ir_version=9)
    checker.check_model(model)
    session = ort.InferenceSession(model.SerializeToString(), providers=["CPUExecutionProvider"])
    prediction, = session.run(None, {"costs": x[:1, :4].astype(np.float32)})
    np.testing.assert_allclose(prediction, x[:1] @ params, atol=1e-5)
    output.mkdir(parents=True, exist_ok=False)
    template = Path(__file__).parent
    shutil.copyfile(template / "bot.py", output / "bot.py")
    meta = json.loads((template / "meta.json").read_text())
    meta.update(based_on="workspace/templates/onnx/train_example.py",
                code_source="CR Online Benchmark ONNX training example",
                weights_source=f"Least squares on {len(x)} PUBLIC samples from train_example.py",
                description="Imitates the cheapest legal play in the public hand.")
    (output / "meta.json").write_text(json.dumps(meta, indent=2) + "\n")
    save(model, output / "policy.onnx")
    print(packages.inspect(packages.directory(output), require_profile=True))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", required=True, type=Path, help="new submission directory")
    parser.add_argument("--steps", type=int, default=64)
    parser.add_argument("--workers", type=int, default=2)
    args = parser.parse_args()
    train(args.output, args.steps, args.workers)
