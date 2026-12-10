"""Exercise each allowed card/form through CRForge's real play and PUBLIC contracts."""

import json
import unittest

from engine.export_cards import _header, _markdown, _metadata
from engine.match import Game
from engine.runtime import distribution_path, tables_path
from engine.season import load_season
from referee.deckbuild import S2, load_rules, submitted_deck
from referee.protocol import SeatProtocol, validate_action
from referee.records import ROOT
from referee.replay import Replay
from workspace.sdk.cr_benchmark import legal_cells, play, wait


CYCLE = ("skeletons", "ice-spirit", "zap", "giant-snowball", "bats", "knight", "cannon", "bomber")


def setup_deck(key, tower, rules):
    # Cycle only cheap cards with linked evolutions, so an evolved Mirror can copy any filler.
    card_id = rules["cards"][key]["d"]
    filler = [option for option in CYCLE if rules["cards"][option]["d"] != card_id]
    data = {"schema": "cr.deck.v1", "cards": [key, *filler[:7]], "tower": tower}
    return submitted_deck(json.dumps(data))


def first_legal(obs, slots, depth, column=4):
    for slot in slots:
        point = min(legal_cells(obs, slot), key=lambda cell: abs(cell[0] - column) + abs(cell[1] - depth), default=None)
        if point is not None:
            return play(slot, *point)
    return wait()


def deploy_form(game, target):
    """Save elixir for the target, cycling until it appears and its selected form is live."""
    protocols = [SeatProtocol(owner) for owner in (0, 1)]
    wanted = (target["d"], target.get("el", 0))
    while game.result() is None:
        own, enemy = [protocol.observation(view) for protocol, view in zip(protocols, game.views(), strict=True)]
        if own["tick"] % 25:
            game.step(wait(), wait())
            continue
        hand = own["players"][0]["hand"]
        target_slots = [i for i, card in enumerate(hand) if card == target["d"]]
        if target["d"] == 28000006 and not game._match.attempts:
            target_slots = [i for i, card in enumerate(hand) if card != target["d"]]
        first = first_legal(own, target_slots or range(4), 1)
        placements = enemy["action_mask"]["placement_masks"]
        ordered = sorted(placements, key=lambda slot: placements[slot]["effective_cost"])
        second = first_legal(enemy, map(int, ordered), 21)
        game.step(validate_action(first, own), validate_action(second, enemy))
        for receipt in reversed(game._match.attempts):
            if (receipt["owner"] == 0 and receipt.get("status") == "executed"
                    and (receipt["card"], receipt.get("form_code")) == wanted):
                return True
    return False


@unittest.skipUnless((distribution_path() / "build.json").is_file(), "Build the pinned CRForge runtime first")
class S2EngineAcceptance(unittest.TestCase):
    def test_static_catalog_matches_locked_tables(self):
        rules, stats = _metadata(tables_path())
        self.assertEqual(rules, load_rules())
        expected = json.loads((ROOT / "seasons" / S2 / "cards_stats.json").read_bytes())
        self.assertEqual({**stats, "cards": {str(key): row for key, row in stats["cards"].items()}}, expected)
        self.assertEqual(len(stats["cards"]), 123)
        self.assertEqual(sum("ev1" in card["forms"] for card in stats["cards"].values()), 45)
        self.assertEqual(sum("hero" in card["forms"] for card in stats["cards"].values()), 18)
        for card in stats["cards"].values():
            if card["rarity"] == "Champion":
                self.assertIsNotNone(card["forms"]["normal"]["ability"])

    def test_ranked_card_exports(self):
        _, stats = _metadata(tables_path())
        normal = stats["cards"][26000003]["forms"]["normal"]
        self.assertEqual((normal["unit"], normal["ranked_hitpoints"], normal["ranked_damage"]),
                         ("Giant", 6339, 404))
        self.assertEqual(stats["cards"][26000003]["forms"]["hero"]["ranked_damage"], 404)
        self.assertEqual(stats["cards"][28000003]["forms"]["normal"]["ranked_damage"], 2372)  # Rocket
        self.assertEqual(stats["cards"][27000008]["forms"]["normal"]["ranked_damage"], 98)  # X-Bow
        self.assertEqual(stats["cards"][27000002]["forms"]["normal"]["ranked_damage"], 425)  # Mortar
        arrows = stats["cards"][28000001]["forms"]["normal"]
        self.assertEqual((arrows["ranked_damage"], arrows["damage_waves"]), (196, 3))
        self.assertIsNone(stats["cards"][28000009]["forms"]["normal"]["ranked_damage"])  # Poison
        self.assertIsNone(stats["cards"][28000006]["forms"]["normal"]["ranked_damage"])  # Mirror
        # Burrowing drill and hero Tombstone first create travel / invulnerable visual objects.
        self.assertEqual(stats["cards"][27000013]["forms"]["normal"]["ranked_hitpoints"], 2098)
        self.assertEqual(stats["cards"][27000009]["forms"]["hero"]["ranked_hitpoints"], 846)
        towers = {row["unit"]: (row["ranked_hitpoints"], row["ranked_damage"])
                  for row in stats["towers"].values()}
        self.assertEqual(towers, {"PrincessTower": (4858, 173), "Cannoneer": (4164, 511),
                                  "DaggerDuchess": (4406, 171), "ChefTower": (4302, 173)})
        season = load_season()
        ids = {c["d"] for deck in season["decks"].values() for c in deck["sp"]}
        self.assertEqual(_header(stats, ids), (ROOT / "workspace/cpp/cards.hpp").read_text())
        self.assertEqual(_markdown(season, stats), (ROOT / "seasons/s1-preview/CARDS.md").read_text())
        s1 = json.loads((ROOT / "seasons/s1-preview/cards_stats.json").read_bytes())
        self.assertEqual(s1["cards"], {str(i): stats["cards"][i] for i in ids})

    def test_hero_and_champion_activate_independent_slots(self):
        cards = ["knight-hero", "archer-queen", "skeletons-ev1", "ice-spirit", "fire-spirit",
                 "arrows", "zap", "cannon"]

        def parsed(keys):
            return submitted_deck(json.dumps({"schema": "cr.deck.v1", "cards": keys, "tower": 159000000}))

        challenger = parsed(cards)
        opponent = parsed(["knight", "goblins", *cards[2:]])
        deploy = {100: (26000072, 13), 175: (26000000, 4)}
        abilities = {125: ("ArcherQueenRapid", 26000072), 285: ("Knight_hero_Ability", 26000000)}
        with Game(challenger, opponent, 10001, max_ticks=310) as game:
            protocol = SeatProtocol(0)
            slots = set()
            while game.result() is None:
                obs = protocol.observation(game.views()[0])
                own = obs["players"][0]
                tick = obs["tick"]
                action = wait()
                if tick in deploy:
                    card, column = deploy[tick]
                    action = first_legal(obs, [own["hand"].index(card)], 1, column)
                    self.assertEqual(action["kind"], "play_card")
                if tick in abilities:
                    ability, card = abilities[tick]
                    state, = [a for a in own["ability_runtime_states"] if a["ability_id"] == ability]
                    self.assertTrue(state["available"])
                    self.assertEqual(state["attributes"]["source_card_id"], card)
                    slots.add(state["attributes"]["controller_slot"])
                    action = {"kind": "activate_ability", "source_entity": state["source_entity"],
                              "ability_id": ability}
                game.step(validate_action(action, obs), wait())
            self.assertEqual(slots, {1, 2})
            activations = [row for row in game.result()["command_attempts"] if row["kind"] == "activate_ability"]
            self.assertEqual([(r["ability_id"], r["status"]) for r in activations],
                             [("ArcherQueenRapid", "executed"), ("Knight_hero_Ability", "executed")])

    def test_all_forms_deploy_with_all_tower_troops(self):
        rules = load_rules()
        towers = tuple(map(int, rules["towers"]))
        enemy = setup_deck("skeletons", towers[0], rules)
        replay_names = set()
        for index, (key, target) in enumerate(rules["cards"].items()):
            tower = towers[index % len(towers)]
            deck = setup_deck(key, tower, rules)
            with self.subTest(key=key, tower=tower), Game(
                    deck, enemy, 10001, max_ticks=2500 if target.get("el") == 1 else 1000) as game:
                views = game.views()
                obs = SeatProtocol(0).observation(views[0])
                self.assertEqual(obs["players"][0]["deck"], tuple(row["d"] for row in deck["sp"]))
                self.assertEqual({row["tower_troop_id"] for row in obs["towers"]
                                  if row["owner"] == 0 and row["tower_kind"] != "king"}, {tower})
                if target.get("el") == 1:
                    self.assertEqual({state["card_id"] for state in obs["players"][0]["evolution_runtime_states"]},
                                     {target["d"]})
                replay = Replay("test")
                replay.capture(views)
                replay_names.update(row["name"] for row in replay.frames[0]["towers"]
                                    if row["owner"] == 0 and row["tower_kind"] != "king")
                self.assertTrue(deploy_form(game, target))
        self.assertEqual(replay_names, {"PrincessTower", "Cannoneer", "DaggerDuchess", "ChefTower"})


if __name__ == "__main__":
    unittest.main()
