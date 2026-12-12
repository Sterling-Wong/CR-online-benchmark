"""Run paired local development matches through the locked S1 referee."""
import argparse
from collections import Counter, defaultdict
from pathlib import Path
import random

from engine.season import load_decks
from referee import calibration_audit, packages, records
from referee.deckbuild import S1
from referee.evaluate import evaluate_many
from referee.rating import seat_score
from referee.runner import official_image

# Independent local development seeds, outside the hosted tuning suite (9001–10000).
BLOCKS = {"train": 1000, "validation": 4000, "holdout": 7000}


def openings(split, series=0):
    rng = random.Random(BLOCKS[split])
    decks = sorted(load_decks())
    rng.shuffle(decks)
    population = range(BLOCKS[split], BLOCKS[split] + 900)
    seeds = rng.sample(population, len(decks))
    if series:
        remaining = sorted(set(population) - set(seeds))
        start = (series - 1) * len(decks)
        if start < 0 or start + len(decks) > len(remaining):
            raise ValueError("local series is outside the available seed range")
        rng.shuffle(remaining)
        seeds = remaining[start:start + len(decks)]
        random.Random(f"s1-local-{split}-{series}").shuffle(decks)
    for index, seed in enumerate(seeds):
        i = index // 2
        left = decks[i] if index % 2 == 0 else decks[-1 - i]
        right = left if index % 2 == 0 else decks[(i + 5) % len(decks)]
        if index % 2 and right == left:
            right = decks[(i + 6) % len(decks)]
        yield [left, right], seed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--candidate", required=True, type=Path)
    parser.add_argument("--opponent", required=True, action="append", type=Path)
    parser.add_argument("--split", required=True, choices=BLOCKS)
    parser.add_argument("--series", type=int, default=0, help="independent set of training, validation or holdout openings")
    parser.add_argument("--offset", type=int, default=0)
    parser.add_argument("--pairs", type=int, default=4)
    parser.add_argument("--workers", type=int, default=2)
    parser.add_argument("--runtime", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    try:
        schedule = list(openings(args.split, args.series))
    except ValueError as error:
        parser.error(str(error))
    end = args.offset + args.pairs
    if args.offset < 0 or args.pairs < 1 or end > len(schedule) or args.workers < 1:
        parser.error("specify a valid opening range and a positive worker count")
    candidate = (packages.directory(args.candidate), {"official": "candidate"})
    opponents = [(packages.directory(p), {"official": f"opponent_{i}"}) for i, p in enumerate(args.opponent)]
    jobs = []
    for decks, seed in schedule[args.offset:end]:
        for opponent in opponents:
            for seats in ((candidate, opponent), (opponent, candidate)):
                jobs.append((seats, decks, seed, {"replay_public": True}))
    results = evaluate_many(jobs, workers=args.workers, stable_compiler=True, season=S1,
                            image=official_image(), runtime=args.runtime.resolve())
    games = []
    by_opponent = defaultdict(Counter)
    outcome_names = {0: "loss", .5: "draw", 1: "win"}
    for receipt in results:
        bots = receipt["spec"]["bots"]
        seat = next(i for i, bot in enumerate(bots) if bot["official"] == "candidate")
        peer = bots[1 - seat]
        score = seat_score(receipt, seat)
        by_opponent[peer["official"]][outcome_names[score]] += 1
        games.append({"match_id": receipt["match_id"], "sha256": receipt["sha256"], "seed": receipt["spec"]["seed"],
                      "deck_ids": receipt["spec"]["deck_ids"], "candidate_seat": seat, "opponent": peer["official"],
                      "score": score, "crowns": receipt["result"].get("crowns") if receipt.get("result") else None,
                      "status": receipt["status"], "timeouts": sum(s["timeouts"] for s in receipt["metrics"])})
    timings = calibration_audit.release_metrics(results, args.runtime.resolve(), [])["decision_timings"]
    report = {"provenance": "local-docker", "split": args.split, "series": args.series, "offset": args.offset, "pairs": args.pairs,
              "decision_timings": timings, "image": results[0]["spec"]["image"],
              "candidate": packages.inspect(candidate[0])["sha256"],
              "opponents": {peer[1]["official"]: packages.inspect(peer[0])["sha256"] for peer in opponents},
              "outcomes": by_opponent, "games": games}
    records.write(args.output, report)
    print(report["candidate"], dict(by_opponent), "faults", sum(g["status"] != "completed" for g in games),
          "timeouts", sum(g["timeouts"] for g in games), flush=True)


if __name__ == "__main__":
    main()
