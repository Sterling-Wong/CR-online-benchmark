"""Starter ONNX runtime entrypoint for a four-score hand policy."""

from pathlib import Path

import numpy as np
import onnxruntime as ort

from cr_benchmark import legal_cells, play, serve, wait


class Policy:
    model = None

    def start(self, _message):
        options = ort.SessionOptions()
        options.intra_op_num_threads = 1
        options.inter_op_num_threads = 1
        path = Path(__file__).with_name('policy.onnx')
        self.models = {}
        self.model = ort.InferenceSession(str(path), sess_options=options, providers=['CPUExecutionProvider'])

        # Optional per-deck heads use sorted base-card IDs, independent of shuffle or seat.
        for head in path.parent.glob("deck-*.onnx"):
            self.models[head.stem] = ort.InferenceSession(str(head), sess_options=options,
                                                          providers=["CPUExecutionProvider"])

    def decide(self, observation):
        mask = observation['action_mask']
        costs = np.array([[mask['placement_masks'].get(str(slot), {}).get('effective_cost', 0)
                           for slot in range(4)]], dtype=np.float32)
        own = next(p for p in observation["players"] if p["owner"] == observation["owner"])
        deck_key = "deck-" + "-".join(map(str, sorted(own["deck"])))
        scores, = self.models.get(deck_key, self.model).run(['scores'], {'costs': costs})
        forward_row = 12 if observation['owner'] == 0 else 19
        for slot in sorted(range(4), key=lambda i: scores[0, i], reverse=True):
            point = min(legal_cells(observation, slot),
                        key=lambda cell: abs(cell[0] - 4) + abs(cell[1] - forward_row),
                        default=None)
            if point is not None:
                return play(slot, *point)
        return wait()


if __name__ == '__main__':
    policy = Policy()
    serve(policy.decide, start=policy.start)
