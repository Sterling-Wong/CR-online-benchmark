"""Deterministic practice, qualification and full-season match schedules."""
import hashlib
import random
from collections import defaultdict
from functools import lru_cache

from .deckbuild import S1, S2


def _rng(commit_sha, salt, domain):
    seed = hashlib.sha256(f"{commit_sha}\0{salt}\0{domain}".encode()).digest()
    return random.Random(int.from_bytes(seed))


def _seed(rand, local):
    # Disjoint positive ranges suitable for the signed engine seed.
    return rand.randrange(10001, 61001) if local else rand.randrange(61001, 2**31)


def _series(opponent, pairs, rand, *, season, phase, category, index, local):
    series = f"{season}-{phase}-{category}-{index:02}"
    for pair, (a, b) in enumerate(pairs):
        seed = _seed(rand, local)
        target = _at(opponent, pair) if isinstance(opponent, tuple) else opponent
        # S1 exchanges the decks held by the two bots while balancing the
        # physical seats. S2 keeps each bot's own deck and only switches seats.
        for seat, seats in enumerate(([a, b], [a, b] if season == S1 else [b, a])):
            yield {"opponent": target, "deck_ids": seats, "challenger_seat": seat,
                   "seed": seed, "series": series, "phase": phase, "category": category,
                   "schedule_id": f"{series}-{pair:02}-{seat}"}


def _validate(deck_ids, gates, stage):
    if len(deck_ids) != 24 or len(set(deck_ids)) != 24:
        raise ValueError("formal schedules require 24 distinct S1 deck IDs")
    if not gates:
        raise ValueError("configure at least one official S1 anchor")
    if stage not in ("pr", "full"):
        raise ValueError("expected pr or full stage")


def _rounds(deck_ids):
    ring = list(deck_ids)
    for _ in range(len(ring) - 1):
        yield list(zip(ring[:12], reversed(ring[12:]), strict=True))
        ring[1:] = [ring[-1], *ring[1:-1]]


def _at(sequence, index):
    return sequence[index % len(sequence)]


def s1_schedule(deck_ids, gates, commit_sha, *, salt, local=False, neighbors=(), stage="pr"):
    """Generate the 144 qualification games or the complementary 456 games."""
    _validate(deck_ids, gates, stage)
    deck_ids = sorted(deck_ids)
    environment = "practice" if local else "official"
    anchor_rounds = set(_rng(commit_sha, salt, environment + "-s1-rounds").sample(range(23), 4))
    rand = _rng(commit_sha, salt, f"{environment}-s1-{stage}")
    rounds = list(_rounds(deck_ids))
    games = []
    if stage == "pr":
        def targets(slot):
            if len(gates) == 6:
                return tuple(gates[slot:]) + tuple(gates[:slot])
            return _at(gates, slot)

        for slot in range(2):
            pairs = [(d, d) for d in deck_ids[12 * slot:12 * (slot + 1)]]
            games.extend(_series(targets(slot), pairs, rand, season=S1,
                                 phase=stage, category="mirror", index=slot, local=local))
        for slot, index in enumerate(sorted(anchor_rounds), start=2):
            games.extend(_series(targets(slot), rounds[index], rand, season=S1,
                                 phase=stage, category="cross", index=index, local=local))
    else:
        pairs = [pair for index, block in enumerate(rounds) if index not in anchor_rounds
                 for pair in block]
        targets = (list(neighbors) + [g for g in gates if g not in neighbors])[:6]
        for index in range(6):
            games.extend(_series(_at(targets, index), pairs[index * 38:(index + 1) * 38],
                                 rand, season=S1, phase=stage, category="cross",
                                 index=index, local=local))
    return games


def s1_fast_sample(rows):
    """Select one mirror and one cross pair per anchor with maximal deck coverage."""
    deck_bits = {deck: 1 << i for i, deck in enumerate(sorted({d for r in rows for d in r["deck_ids"]}))}
    groups = defaultdict(list)
    for first, second in zip(rows[::2], rows[1::2], strict=True):
        a, b = first["deck_ids"]
        groups[first["category"], first["opponent"]].append((deck_bits[a] | deck_bits[b], (first, second)))
    # Cross pairs consume two cards each. Choose the more constrained mirrors
    # after cross pairs so each independent set of mirror candidates can avoid
    # the occupied cards. Keep only a deck-set key in the search cache.
    buckets = [groups[key] for key in sorted(groups)]
    upper = [0] * (len(buckets) + 1)
    for index in range(len(buckets) - 1, -1, -1):
        upper[index] = upper[index + 1] + buckets[index][0][0].bit_count()

    @lru_cache(maxsize=None)
    def choose(index, used, target):
        if index == len(buckets):
            return () if used.bit_count() >= target else None
        bucket = buckets[index]
        for choice, (mask, _) in enumerate(bucket):
            new_used = used | mask
            if new_used.bit_count() + upper[index + 1] >= target:
                suffix = choose(index + 1, new_used, target)
                if suffix is not None:
                    return (choice, *suffix)
        return None

    for target in range(upper[0], -1, -1):
        choices = choose(0, 0, target)
        if choices is not None:
            return [row for bucket, choice in zip(buckets, choices, strict=True) for row in bucket[choice][1]]
    raise ValueError("no fast sample from the supplied S1 schedule")


def s1_neighbors(standings, estimate, *, exclude=()):
    """Pick up to six near the PR estimate once the community ladder reaches ten."""
    available = {key: value for key, value in standings.items() if key not in exclude}
    if len(available) < 10:
        return ()
    return _nearest(available, estimate, 6)


def _nearest(standings, estimate, limit):
    return sorted(standings, key=lambda key: (abs(standings[key] - estimate), key))[:limit]


def gatekeepers(standings, limit=6):
    """Choose distinct representatives across the full score spread."""
    ranked = sorted(standings, key=lambda key: (standings[key], key))
    if len(ranked) <= limit:
        return ranked
    return [ranked[round(i * (len(ranked) - 1) / (limit - 1))] for i in range(limit)]


def s2_neighbors(standings, estimate, commit_sha, *, salt, exclude=()):
    available = {key: value for key, value in standings.items() if key not in exclude}
    if len(available) <= 18:
        return sorted(available)
    gates = gatekeepers(available, 4)
    for key in gates:
        available.pop(key)
    close = _nearest(available, estimate, 10)
    for key in close:
        available.pop(key)
    wider = _rng(commit_sha, salt, "s2-neighbors").sample(sorted(available), 4)
    return gates + close + wider


def _duel_pairs(rand):
    # Reject fixed points so each lineup slot faces a different slot.
    slots = rand.sample(range(5), 5)
    while any(slot == i for i, slot in enumerate(slots)):
        slots = rand.sample(range(5), 5)
    return enumerate(slots)


def s2_schedule(deck_ids, gates, commit_sha, *, salt, local=False, duel_gates=(), neighbors=(), stage="pr"):
    """Generate 120 qualification games or the complementary 180 games."""
    _validate(deck_ids, gates, stage)
    rand = _rng(commit_sha, salt, f'{"practice" if local else "official"}-s2-{stage}')
    shuffled = sorted(deck_ids)
    rand.shuffle(shuffled)
    games = []

    def append(category, index, pairs, opponent):
        games.extend(_series(opponent, pairs, rand, season=S2, phase=stage,
                             category=category, index=index, local=local))

    if stage == "pr":
        # Five sliding blocks of six distinct opponents cover all 24 S1 archetypes.
        for index in range(6):
            pairs = [(i, _at(shuffled, i * 6 + index)) for i in range(5)]
            append("gauntlet", index, pairs, _at(gates, index))
        for index in range(6):
            if index < len(duel_gates):
                append("duel", index, _duel_pairs(rand), duel_gates[index])
            else:
                pairs = [(i, _at(shuffled, i * 6 + index + 6)) for i in range(5)]
                append("gauntlet", 6 + index, pairs, _at(gates, index + 6))
    else:
        for index in range(18):
            if targets := neighbors or duel_gates:
                append("duel", index, _duel_pairs(rand), _at(targets, index))
            else:
                # The first official S2 submission needs opponents before a ladder exists.
                append("gauntlet", index, enumerate(rand.sample(shuffled, 5)),
                       _at(gates, index))
    return games


def smoke_schedule(deck_ids, opponent, *, season=S1):
    if len(deck_ids) < 3:
        raise ValueError("smoke requires at least three S1 decks")
    rand = _rng("smoke", "cr-benchmark", season)
    chosen = rand.sample(sorted(deck_ids), 3)
    pairs = [(chosen[0], chosen[0]), tuple(chosen[1:])] if season == S1 else [
        (0, chosen[0]), (4, chosen[1]),
    ]
    return list(_series(opponent, pairs, rand, season=season, phase="smoke",
                        category="smoke", index=0, local=True))
