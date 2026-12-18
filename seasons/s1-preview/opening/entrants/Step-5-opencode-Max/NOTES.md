# Step-5-opencode-Max

Handwritten C++20 entry for the S1 fixed-deck arena.

## Strategy

- Reads the current public observation only; no network, model weights, or external assets.
- Classifies cards by official SDK stats and uses separate logic for spells, buildings, tanks, swarms, air units, and win conditions.
- Detects the most dangerous visible enemy unit on the approaching side, with earlier responses for fast damage units and building-only attackers.
- Scores defensive options by cost efficiency, air coverage, splash, and threat pressure; spells are valued by actual cluster damage.
- Selects offensive lanes from tower health and the active push, places units near bridges or behind spawners, and uses low-tower spells as finishers.
- Activates hero abilities only when nearby combat or an established push makes them useful.

## Known limitations

The bot is heuristic rather than a search agent. It does not infer hidden cards, precisely track opponent elixir, or simulate future engine states, so fast cycles and high-tempo opponents can still create unfavorable trades.
