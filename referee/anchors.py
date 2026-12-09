"""Read official gatekeepers and calibrate their ratings in an offline round robin."""
import argparse
from itertools import combinations
import json
import math
from pathlib import Path

from engine.season import load_decks

from . import packages
from .deckbuild import S1, S2
from .evaluate import evaluate_many
from .rating import fit_rating, seat_score
from .records import ROOT, write
from .schedule import s1_schedule, s2_schedule


def load_anchors(season=S1):
    if season not in (S1, S2):
        raise ValueError("unknown anchor season")
    config = json.loads((ROOT / "seasons" / season / "anchors.json").read_bytes())
    anchors = config["anchors"]
    ids = [entry["id"] for entry in anchors]
    if (config["schema"] != "cr.anchors.v1" or not anchors or len(set(ids)) != len(ids)
            or not config["salt"]
            or any(entry["rating"] is not None
                   and (type(entry["rating"]) not in (float, int) or not math.isfinite(entry["rating"]))
                   for entry in anchors)):
        raise ValueError("invalid official anchor configuration")
    return config


def anchor_opponent(entry):
    packages.check_name(entry["package"])
    files = packages.directory(ROOT / entry["package"])
    if path := entry.get("lineup"):
        packages.check_name(path)
        files["decks.json" if Path(path).name == "decks.json" else "deck.json"] = (ROOT / path).read_bytes()
    version = packages.inspect(files)
    if entry.get("sha256", version["sha256"]) != version["sha256"]:
        raise ValueError(f"official anchor {entry['id']} differs from its calibrated package")
    return files, {"official": entry["id"]}


def _freeze(config, ratings, entries, output):
    values = [{**entry, "sha256": packages.inspect(entries[entry["id"]][0])["sha256"],
               "rating": round(ratings[entry["id"]]["rating"], 4),
               "calibration_ci": [round(ratings[entry["id"]][v], 4) for v in ("low", "high")]}
              for entry in config["anchors"]]
    write(output, {**config, "anchors": values})


def calibrate(output, *, workers=2, local=False, season=S1):
    config = load_anchors(season)
    base = config if season == S1 else load_anchors(S1)
    entries = {entry["id"]: anchor_opponent(entry)
               for entry in {entry["id"]: entry for document in (base, config)
                             for entry in document["anchors"]}.values()}
    decks = list(load_decks())
    jobs = []

    def append(rows, a, b):
        for row in rows:
            seats = (entries[a], entries[b]) if row["challenger_seat"] == 0 else (entries[b], entries[a])
            jobs.append((seats, row["deck_ids"], row["seed"], {
                "competition": row, "replay_public": False,
            }))

    salt = config["salt"] + "-calibration"
    targets = [entry["id"] for entry in config["anchors"]]
    for a, b in combinations(targets, 2):
        if season == S1:
            for stage in ("pr", "full"):
                append(s1_schedule(decks, [b], a + "/" + b, salt=salt, local=True, stage=stage), a, b)
        else:
            append(s2_schedule(decks, [b], a + "/" + b, salt=salt, local=True,
                               stage="full", neighbors=[b]), a, b)
    if season == S2:
        for a in targets:
            gates = [entry["id"] for entry in base["anchors"]]
            rows = s2_schedule(decks, gates, a, salt=salt, local=True)
            for row in rows:
                append([row], a, row["opponent"])

    receipts = evaluate_many(jobs, season=season, workers=workers, local=local)
    bad = [receipt for receipt in receipts if receipt["status"] != "completed"]
    if bad:
        raise ValueError(f"anchor calibration has {len(bad)} bot faults; inspect {bad[0]['match_id']}")
    games = [(*(bot["official"] for bot in receipt["spec"]["bots"]), seat_score(receipt, 0))
             for receipt in receipts]
    ratings = fit_rating(games, reference=config["reference"])
    _freeze(config, ratings, entries, output)
    return ratings


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--season", choices=(S1, S2), default=S1)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--workers", type=int, default=2)
    parser.add_argument("--local", action="store_true", help="run trusted official packages on the host")
    args = parser.parse_args()
    print(json.dumps(calibrate(args.output, workers=args.workers, local=args.local, season=args.season),
                     ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
