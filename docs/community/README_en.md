# CR Online Benchmark — English Quickstart & Agent Guide

Build, evaluate, and submit a Clash Royale bot against the pinned **CRForge `16.635.8`** simulator (level-16 equalized ranked rules, fair public seat observations). Both **handwritten C++20 (`code`)** and **CPU ONNX (`model`)** tracks share the same `cr-benchmark.v1` protocol and Bradley–Terry rating scale. S1 uses the original Strong at zero. S2 and the overall board use Weak at zero. A 200-point lead corresponds to about 76% expected score, with draws counted as half a point.

**Open Arena & Generalization**: This platform is an open AI strategy arena with public rankings. Submitted bots face not only the official sparring bots, but also unknown strategies from other developers and AI models across full season schedules and season finals. Official sparring bots are meant for development testing, diagnostics, and strength calibration—design your policy for the full target season schedule, generalization across decks and seats (`0`/`1`), and competitiveness against unseen opponents rather than overfitting to fixed sparring bots.

---

## 1. Clarify Your Entry (For Coding Agents)

Identify three choices from context and ask only for missing items:
1. **Starting point**: From scratch | Existing runnable bot | Migrating an existing ranked entry to another season.
2. **Target season(s)**: `S1` (24 assigned decks) | `S2` (custom 1-deck or 5-deck duel) | `All open` (currently S1 + S2; submit one package and PR per season using the exact same GitHub login, slug, and track so official scores are weighted equally on the overall board after S1 is converted to the Weak baseline).
3. **Track** (when starting from scratch): Handwritten C++20 (`code`) | CPU ONNX model (`model`). For `model` (ONNX), confirm with the user whether training runs locally or on a cloud host (and ask for the connection details if using a cloud host) before running `--training` setup.

---

## 2. Environment Setup & Quickstart Commands

Prerequisites: Linux x86-64 or WSL2, Python 3.12 (`.venv`), JDK 21, and Docker Engine (or `--local` with host `g++`/Python when debugging your own trusted code). Follow the [setup commands](../../README.md#环境说明与本地配置) to build CRForge and fetch pinned assets, then run:

```bash
# 1. Verify toolchain, CRForge runtime, PPO_BASIC_128 anchor, and images
python workspace/doctor.py                             # add --training for ONNX, --local without Docker

# 2. Initialize and preflight a starter package (change s1->s2 or code->model as needed)
python workspace/scaffold.py s1 code alice__first      # optional: --written-by ai --model "..." --tool "..."

# 3. Compile (C++) / single match / fast symmetric multi-anchor or A-B batch test
python workspace/cpp/build.py submissions/s1/alice__first --output /tmp/bot
python workspace/play.py --bot-a submissions/s1/alice__first --bot-b bots/mid --deck-a p01 --deck-b p02 --seed 1 --summary --no-publish
python workspace/arena.py submissions/s1/alice__first --opponent mid strong ppo --pairs 4 --workers 2

# 4. After filling out metadata and freezing the package, run static preflight, smoke, then challenge
python workspace/check.py submissions/s1/alice__first --author alice
python workspace/check.py submissions/s1/alice__first --author alice --smoke
python workspace/challenge.py submissions/s1/alice__first --fast --workers 2   # omit --fast for the 144/120-game standard tier

# 5. Inspect loss replays and specific board frames in terminal
python workspace/inspect_replay.py "$replay_path" --window 1500:1850  # set replay_path to an actual replay file first
```

- **ONNX training**: Install `engine/requirements.txt`, `requirements-bot.lock`, and `onnx==1.18.0`; run `python workspace/templates/onnx/train_example.py --workers 2 --output .runtime/scratch/onnx-example` (then copy trained `bot.py` and `.onnx` into your scaffolded submission directory), and use `PublicEnv` / `VectorPublicEnv` in [workspace/training.py](../../workspace/training.py).
- **S1 sparring**. Local `challenge.py` runs against all six official anchors by default, including Expert E24 and Master M169. The fast, standard, and full tiers allocate 4, 24, and 100 games per anchor, respectively. See [S1 season rules and ratings](../../seasons/s1-preview/README.md).
- **S2 custom decks**: Pass `--season s2 --deck-a 0 --deck-b p02` (or `0..4` for lineup slots) to `play.py`.
- **Local execution**: `check.py` accepts `--local` only with `--smoke`. `challenge.py` also accepts `--local` for your own trusted code.
- **Workspace hygiene**: Keep strategy development inside this repository workspace without reading unrelated external files; do not modify referee, engine, SDK, official bots, or season configs.

---

## 3. Essential Technical Facts & Track Budgets

- **Card lookup rule (avoid context bloat)**: Never read a full `cards_stats.json` into context. Inspect C++ structs via `sed -n '/^struct Stats {/,/^};/p; /^struct Card {/,/^};/p' workspace/cpp/cards.hpp`. Use `cr::cards::find(id)` / `find_stats(id, form)` for hand cards, and `cr::cards::airborne(entity.name)` / `find_by_unit(entity.name)` for board entities—**never pass `Entity.native_data_global_id` to `find()`**.
- **Key observation pitfalls**: `1 tick = 50 ms`, decision every `5 ticks` (`0.25 s`); `x`/`col` is NOT mirrored between seats `0` and `1` (only `y`/`row` flips via `own_y()`/`own_row()`); check `effective_elixir` and `pending_actions` for queued plays; `tower.active` reflects `alive` (a dormant King Tower still reports `active: true`); `area`/`projectile` entities have `hitpoints: null`; deduplicate enemy `action_position_revealed` events by `native_event_id`.
- **Track budgets & limits**:
  - `code` (C++20): `1 CPU`, `192 MiB`, `16` procs/threads; `15 s` startup, `200 ms`/step, `40 s` cumulative; `≤ 32` files / `1 MiB`; single `bot.cpp` + headers; no weights; do not copy official SDK files into your package.
  - `model` (ONNX): `1 CPU`, `768 MiB`, `48` procs/threads; `30 s` startup, `2 s`/step, `75 s` cumulative; `≤ 256` files / `100 MiB`; at least one full `.onnx`; no `requirements.txt` or Git LFS pointers.
  - Both tracks: first `14` step timeouts degrade to `wait()`; the `15th` forfeits (`timeout_limit`).

---

## 4. Submitting a Pull Request

1. Place your package in `submissions/<s1|s2>/<GitHub-login>__<bot-slug>/` and fill out all required `meta.json` fields (`written_by` in `human`/`ai`/`human+ai`, plus accurate `code_source`, `weights_source`, `license`, and `based_on`). Optional UTF-8 `NOTES.md` is capped at `64 KiB`. In S2, ordinary authors keep at most one active entry per track (update the same directory to replace it).
2. After any package change, freeze it again and rerun static preflight, smoke, and challenge in order. Show the user the diff, `meta.json`, smoke test, and `challenge.py` `summary.md` evidence for explicit approval before pushing and opening a PR touching only your single submission directory. In the PR, summarize the smoke and challenge results with the estimated BT rating, faults, timeouts, and latency. Say whether you used the host or Docker, and omit links to local replay files.
3. Each new commit needs fresh approval. If the PR already has `benchmark-approved`, a maintainer must remove and reapply it after review. Confirm that the archived qualification matches the latest head before merging.
4. Approved PR heads run `144` (S1) or `120` (S2) qualification games; merged versions reuse those receipts and complete `600` (S1) or `300` (S2) games for the official joint Bradley–Terry leaderboard.

---

## 5. Full Reference Documentation (Chinese Authoritative Specs)

[Rules & Ratings](../reference/RULES.md) · [Mechanics & Protocol](../reference/GAME_AND_PROTOCOL.md) · [Tools, Experiments & Replay v1](../reference/TOOLS_AND_EVAL.md) · [S1 Season](../../seasons/s1-preview/README.md) · [S2 Season](../../seasons/s2-deckbuild/README.md) · [Community Governance](GOVERNANCE.md) · [Leaderboard](../../LEADERBOARD.md)
