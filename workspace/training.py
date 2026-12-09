"""In-process self-play on the same public decisions as a benchmark seat."""
import json
from contextlib import ExitStack

from engine.match import Game
from referee.protocol import SeatProtocol, validate_action


class PublicEnv:
    """Use as a context manager. One reset starts a fresh, seeded episode."""

    def __init__(self):
        self._resources = ExitStack()
        self._game = None

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self._game = None
        return self._resources.__exit__(*exc)

    def _observe(self):
        # Match the types seen by json.loads in an external Python BOT.
        self._views = tuple(json.loads(json.dumps(protocol.observation(raw), allow_nan=False))
                            for protocol, raw in zip(self._protocols, self._game.views(), strict=True))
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
