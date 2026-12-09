"""In-process self-play on the same public decisions as a benchmark seat."""
import json
import multiprocessing
from concurrent.futures import ProcessPoolExecutor
from contextlib import ExitStack

from engine.match import Game
from referee.protocol import SeatProtocol, validate_action


def _wire_containers(value):
    """Convert native PUBLIC tuples to the lists seen by external policies."""
    if isinstance(value, dict):
        return {str(key): _wire_containers(item) for key, item in value.items()}
    if isinstance(value, (tuple, list)):
        return [_wire_containers(item) for item in value]
    return value


class PublicEnv:
    """Use as a context manager. One reset starts a fresh, seeded episode."""

    def __init__(self, *, fast=False):
        self.fast = fast
        self._resources = ExitStack()
        self._game = None

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self._game = None
        return self._resources.__exit__(*exc)

    def _observe(self):
        views = tuple(protocol.observation(raw) for protocol, raw in
                      zip(self._protocols, self._game.views(), strict=True))
        if self.fast:
            self._views = tuple(_wire_containers(view) for view in views)
        else:
            self._views = tuple(json.loads(json.dumps(view, allow_nan=False)) for view in views)
        return self._views

    def reset(self, deck_a="p01", deck_b="p02", seed=1):
        self._resources.close()
        self._game = None
        self._protocols = (SeatProtocol(0), SeatProtocol(1))
        self._game = self._resources.enter_context(Game(deck_a, deck_b, seed))
        return self._observe()

    def step(self, action_a, action_b):
        """Return ((observation_a, observation_b), None) or (None, public_result)."""
        if self._game is None or self._game.result() is not None:
            raise RuntimeError("reset the environment before stepping")
        actions = (validate_action(action, obs)
                   for action, obs in zip((action_a, action_b), self._views, strict=True))
        self._game.step(*actions)
        result = self._game.result()
        if result is None:
            return self._observe(), None
        return None, {key: result[key] for key in ("complete", "winner", "tick", "crowns", "finish")}


# Each spawned process owns a JVM and exactly one episode stream.
def _start_worker(fast):
    global _worker_env
    _worker_env = PublicEnv(fast=fast)


def _worker_call(method, args):
    return getattr(_worker_env, method)(*args)


class VectorPublicEnv:
    """Run independent PublicEnv instances in parallel, preserving seat and lane order."""

    def __init__(self, workers=2, *, fast=True):
        if workers < 1:
            raise ValueError("workers must be positive")
        self._stack = ExitStack()
        self._lanes = [self._stack.enter_context(ProcessPoolExecutor(
            max_workers=1, mp_context=multiprocessing.get_context("spawn"),
            initializer=_start_worker, initargs=(fast,))) for _ in range(workers)]

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self._stack.close()

    def _batch(self, method, rows):
        if len(rows) != len(self._lanes):
            raise ValueError("supply one argument tuple per environment")
        futures = [lane.submit(_worker_call, method, args) for lane, args in zip(self._lanes, rows)]
        return [future.result() for future in futures]

    def reset(self, openings):
        """Pass one (deck_a, deck_b, seed) tuple per environment."""
        return self._batch("reset", openings)

    def step(self, action_pairs):
        return self._batch("step", action_pairs)

    def reset_at(self, index, deck_a, deck_b, seed):
        """Start a new episode in a single finished lane."""
        return self._lanes[index].submit(_worker_call, "reset", (deck_a, deck_b, seed)).result()
