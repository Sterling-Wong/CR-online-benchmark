"""Measure single-cast princess tower damage with the locked level-16 S1/S2 rules."""
import json

from engine.match import Game
from referee.deckbuild import load_rules, submitted_deck
from referee.protocol import SeatProtocol
from workspace.sdk.cr_benchmark import legal_cells, play, wait

# Remote spawning spells inflict troop damage dependent on the opponent's response.
DIRECT = ("fireball", "arrows", "rocket", "freeze", "lightning", "zap", "poison",
          "the-log", "tornado", "earthquake", "giant-snowball", "rage")


def damage(key):
    options = load_rules()["cards"]
    filler = ["bats", "skeletons", "knight", "cannon", "bomber", "ice-spirit", "goblins"]
    deck = submitted_deck(json.dumps(dict(schema="cr.deck.v1", cards=[key, *filler], tower=159000000)))
    for seed in range(10001, 10041):
        protocol = SeatProtocol(0)
        cast = False
        with Game(deck, deck, seed, max_ticks=650) as game:
            while game.result() is None:
                obs = protocol.observation(game.views()[0])
                target = next(t for t in obs["towers"] if t["owner"] == 1 and t["tower_kind"] == "princess_left")
                if obs["tick"] == 0:
                    before = target["hitpoints"]
                hand = obs["players"][0]["hand"]
                if obs["tick"] > 100 and options[key]["d"] not in hand and not cast:
                    break
                action = wait()
                if not cast and options[key]["d"] in hand:
                    slot = hand.index(options[key]["d"])
                    point = (target["position"][0] // 1000, target["position"][1] // 1000)
                    closest = min(legal_cells(obs, slot),
                                  key=lambda c: abs(c[0] - point[0]) + abs(c[1] - point[1]), default=None)
                    if closest is not None:
                        action = play(slot, *closest)
                        cast = True
                if cast and obs["tick"] >= 600:
                    if not any(row.get("status") == "executed" for row in game._match.attempts):
                        raise RuntimeError(f"{key} cast was not executed")
                    return before - target["hitpoints"]
                game.step(action, wait())
    raise RuntimeError(f"{key} did not occur in the opening hand")


if __name__ == "__main__":
    print(json.dumps({key: damage(key) for key in DIRECT}, indent=2))
