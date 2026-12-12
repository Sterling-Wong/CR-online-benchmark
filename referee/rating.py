"""Bradley–Terry ratings on the 400-points-per-decade scale."""
import math
import random
from collections import defaultdict

SCALE = 400 / math.log(10)


def _probability(log_odds):
    if log_odds >= 0:
        return 1 / (1 + math.exp(-log_odds))
    odds = math.exp(log_odds)
    return odds / (1 + odds)


def _root(target, opponents):
    low, high = -40.0, 40.0
    for _ in range(45):
        middle = (low + high) / 2
        expected = sum(n * _probability(middle - rating) for rating, n in opponents)
        if expected < target:
            low = middle
        else:
            high = middle
    return (low + high) / 2


def fixed_rating(results, anchors):
    """Fit one entrant against the calibrated opponents it faced."""
    totals = defaultdict(lambda: [0.5, 1])
    for opponent, score in results:
        if opponent in anchors and anchors[opponent] is not None:
            totals[opponent][0] += score
            totals[opponent][1] += 1
    if not totals:
        return None
    opponents = [(anchors[key] / SCALE, n) for key, (_, n) in totals.items()]
    return _root(sum(w for w, _ in totals.values()), opponents) * SCALE


def _group(games):
    edges = defaultdict(lambda: [0, 0, 0])
    for a, b, score in games:
        if a == b:
            continue
        if score not in (0, 0.5, 1):
            raise ValueError("match score must be 0, 0.5 or 1")
        if a > b:
            a, b, score = b, a, 1 - score
        edges[a, b][int(score * 2)] += 1
    return edges


def _connected(edges, reference):
    graph = defaultdict(set)
    for a, b in edges:
        graph[a].add(b)
        graph[b].add(a)
    connected, stack = {reference}, [reference]
    while stack:
        for node in graph[stack.pop()] - connected:
            connected.add(node)
            stack.append(node)
    return connected


def _fit(edges, reference, initial=None):
    """Solve the regularized log-likelihood by simultaneous stable MM updates."""
    graph = defaultdict(list)
    wins = defaultdict(float)
    for (a, b), (loss, draw, win) in edges.items():
        # One virtual draw per observed matchup makes separated samples estimable.
        count = loss + draw + win + 1
        graph[a].append((b, count))
        graph[b].append((a, count))
        wins[a] += win + 0.5 * (draw + 1)
        wins[b] += loss + 0.5 * (draw + 1)
    strength = {name: initial[name] if initial is not None else 1.0 for name in graph}
    strength[reference] = 1.0
    for _ in range(600):
        updated = {name: wins[name] / sum(n / (value + strength[peer]) for peer, n in graph[name])
                   for name, value in strength.items() if name != reference}
        origin = wins[reference] / sum(n / (1 + strength[peer]) for peer, n in graph[reference])
        updated = {name: value / origin for name, value in updated.items()}
        updated[reference] = 1.0
        if max(abs(math.log(value / strength[name])) for name, value in updated.items()) < 1e-6:
            return updated
        strength = updated
    return strength


def _sample(counts, rand):
    # Equivalent to resampling each game within its matchup. Sampling the
    # two binomial marginals avoids regenerating every individual game.
    length = sum(counts)
    losses = rand.binomialvariate(length, counts[0] / length)
    others = counts[1] + counts[2]
    draws = rand.binomialvariate(length - losses, counts[1] / others) if others else 0
    return [losses, draws, length - losses - draws]


def fit_rating(games, *, reference="weak", bootstrap=200, keep_samples=False, seed=0):
    """Joint ratings and deterministic stratified 95% Bootstrap intervals.

    Disconnected entrants have no defensible rating on the reference scale.
    """
    if not isinstance(bootstrap, int) or bootstrap < 0:
        raise ValueError("bootstrap must be a nonnegative integer")
    grouped = _group(games)
    connected = _connected(grouped, reference)
    edges = {key: grouped[key] for key in sorted(grouped) if key[0] in connected}
    if not edges:
        return {}
    fitted = _fit(edges, reference)
    intervals = {name: [] for name in fitted}
    rand = random.Random(seed)
    for _ in range(bootstrap):
        sample = {key: _sample(counts, rand) for key, counts in edges.items()}
        for name, value in _fit(sample, reference, fitted).items():
            intervals[name].append(math.log(value) * SCALE)
    result = {}
    for name, value in fitted.items():
        rating = math.log(value) * SCALE
        values = sorted(intervals[name])
        result[name] = {"rating": rating,
                        "low": values[int((bootstrap - 1) * 0.025)] if values else None,
                        "high": values[math.ceil((bootstrap - 1) * 0.975)] if values else None}
        if name == reference:
            result[name].update(low=0.0, high=0.0)
        if keep_samples:
            result[name]["samples"] = intervals[name]
    return result


def seat_score(receipt, seat):
    winner = (receipt["result"]["winner"] if receipt["status"] == "completed"
              else 1 - receipt["fault"]["seat"])
    return 0.5 if winner is None else float(winner == seat)
