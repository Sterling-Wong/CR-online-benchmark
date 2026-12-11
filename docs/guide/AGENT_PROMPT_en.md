# Competition Prompts for Coding Agents

**Task**: Help the user develop, locally evaluate and submit a Clash Royale bot for the CR Online Benchmark (CRForge 16.635.8, level-16 equalized ranked rules, fair public seat observations)—either a handwritten C++20 policy (`code`) or a CPU ONNX model (`model`)—delivered via a Pull Request touching only a single submission directory.

---

## 1. Clarify the Entry First

Use the conversation and working directory to identify four things—**ask only for missing choices**:

1. **Starting point**: From scratch | Existing runnable bot | Migrating an existing ranked entry to another season?
2. **Target season(s)**: `S1` (fixed 24 decks) | `S2` (custom lineup duel) | `All open` (currently S1 + S2; submit one package and PR per season, using the same login, slug and track so official scores combine into the overall leaderboard).
3. **Track** (when starting from scratch): Handwritten C++20 (`code`) | CPU ONNX model (`model`).
4. **Standard timed benchmark**: `Standard timed run` (after passing environment checks, run `python workspace/timer.py start <pkg>` before coding, check remaining time with `timer.py check` / `status`, pause/resume on rate limits or breaks, and run `timer.py finish` to export `timeline.json` and `conditions-draft.md`) | `Untimed open run`.

**Recommended time & default timer budgets for a standard benchmark run** (override with `--budget <minutes>`):

| Track | Recommended Time | Default `timer.py` Budget | Notes |
| --- | --- | --- | --- |
| **Handwritten C++ (`code`)** | **3–4 hours** | `180 min` (3 h) | Covers design, local matches, repeated `challenge.py` evaluation and replay-guided iteration |
| **ONNX Model (`model`)** | **8–16 hours** | `480 min` (8 h) | Covers parallel sampling, training, ONNX export/verification and iterative tuning |

---

## 2. Minimum Reading (4 Files Including This Page)

Pick one row to start coding or training right away. When adding a second season, only read the extra season card.

| Route | 1. Season card | 2. Implementation guide | 3. Code / training entry |
| --- | --- | --- | --- |
| **S1 × C++** | [S1 fixed decks](agent/S1.md) | [B · C++20 guide](agent/B.md) | [Observation & action API](../../workspace/cpp/cr_arena.hpp) |
| **S2 × C++** | [S2 custom lineup](agent/S2.md) | [B · C++20 guide](agent/B.md) | [Observation & action API](../../workspace/cpp/cr_arena.hpp) |
| **S1 × ONNX** | [S1 fixed decks](agent/S1.md) | [C · ONNX training](agent/C.md) | [Sampling & export example](../../workspace/templates/onnx/train_example.py) |
| **S2 × ONNX** | [S2 custom lineup](agent/S2.md) | [C · ONNX training](agent/C.md) | [Sampling & export example](../../workspace/templates/onnx/train_example.py) |

- **Existing runnable bot**: Read the target season card, then follow [A · Package & submit](agent/A.md).
- **Existing ranked entry entering a new season**: Follow [D · Cross-season migration](agent/D.md) → target season card → [A · Package & submit](agent/A.md).

---

## 3. Clash Royale Quick Reference (Read When Writing/Training; Skip for Packaging Only)

- **Core loop**: 1v1 real-time card battle. Elixir regenerates continuously; spend elixir to deploy troops, buildings or spells onto legal tiles to defend your towers and destroy the opponent's towers.
- **Arena & win condition**: `18×32` tiles (`1000` units/tile). The river crosses `y≈16` with two bridges near `x=3.5` and `x=14.5`. Each side has 2 side towers (customizable tower troops in S2) and 1 king tower (activates when damaged or after a side tower falls). Destroying the king tower wins immediately. After `180 s`, more crowns wins; ties enter up to `120 s` of sudden death (first tower wins), followed by a simultaneous HP-drain tiebreaker.
- **Elixir & hand cycle**: Start at `6`, cap at `10`. One elixir takes ~`2.8 s` (`0–120 s`), `1.4 s` (`120–240 s`), and `0.93 s` (final `60 s` of overtime). Four of eight cards are in hand; played cards cycle to the back. Enemy hidden hand and exact elixir are not visible—track revealed plays to infer cycle and elixir balance.
- **Tactics & timing**: Level-16 equalized play; your seat acts every `5 ticks` (`0.25 s`). Most units have ~`1 s` deployment delay (check `deployment_runtime`). Ground units cross bridges; air units cross the river; central buildings pull building-targeting win conditions; always match air threats with air-targeting counters. Evolutions charge via repeated plays; heroes/champions can activate abilities when listed in `ability_sources` with sufficient elixir.

---

## 4. Card Data, Budgets & Local Commands

### Card lookups (never load a full `cards_stats.json` into context)
- **C++ type summary**: `sed -n '/^struct Stats {/,/^};/p; /^struct Card {/,/^};/p' workspace/cpp/cards.hpp`
- **Hand cards**: `cr::cards::find(id)` / `cr::cards::find_stats(id, form)` — use `ranked_hitpoints`, `ranked_damage`, and `ranked_crown_damage` (level-16 values).
- **Board entities (important!)**: Use `cr::cards::airborne(entity.name)` and `cr::cards::find_by_unit(entity.name)` (shared/spawned unit names may return `nullptr`). **Never pass `Entity.native_data_global_id` to `find()`**—it is not a card ID.
- **Overview & single-card JSON**: Browse [S1 CARDS.md](../../seasons/s1-preview/CARDS.md) or [S2 lineup rules](../../seasons/s2-deckbuild/README.md). To inspect one card's JSON (switch to `s2-deckbuild` for S2):
  ```bash
  python3 -c 'import json, sys; print(json.dumps(json.load(open(sys.argv[1]))["cards"][sys.argv[2]], indent=2))' seasons/s1-preview/cards_stats.json 26000000
  ```

### Track budgets & timeout policy
- **C++ (`code`)**: `1 CPU`, `192 MiB`, `16` procs/threads; `15 s` startup, `200 ms`/step, `40 s` cumulative; package `≤ 32` files / `1 MiB`.
- **ONNX (`model`)**: `1 CPU`, `768 MiB`, `48` procs/threads; `30 s` startup, `2 s`/step, `75 s` cumulative; package `≤ 256` files / `100 MiB`.
- **Timeout tolerance (both tracks)**: First `14` step timeouts per seat degrade to `wait()`; the `15th` forfeits the match (`timeout_limit`).

### Local workflow
1. `python workspace/doctor.py` (`--local` for host toolchain, `--training` for ONNX training).
2. `python workspace/scaffold.py <s1|s2> <code|model> <login>__<slug>` to initialize and preflight a starter package.
3. For standard timed evaluations, start `python workspace/timer.py start <pkg> [--budget MINUTES]` after environment checks, check remaining time via `python workspace/timer.py check` (or `status`), pause/resume on interruptions, and export `timeline.json` + `conditions-draft.md` via `python workspace/timer.py finish` (kept under `.runtime/timer/`, outside the PR). While running, `check.py --smoke` and `challenge.py` automatically append snapshots and score milestones.
4. For ONNX training, inspect [a real observe example](PROTOCOL.md#完整-observe-样例) and [PublicEnv / VectorPublicEnv](../../workspace/training.py); run `train_example.py` on a fresh directory.
5. Use [local command examples](../../AGENT_PROMPT.md#五本地命令速查) for `build.py`, `play.py` (sparring bots: `bots/weak`, `bots/mid`, `bots/strong`), `check.py --smoke`, `challenge.py --fast` (prints capped-elixir rate, unused abilities & worst-deck replays), and `python workspace/inspect_replay.py PATH [--all-events]`. Full practice records 1 in 11 replays.
6. Before opening a PR, show the user the diff, `meta.json`, test evidence and draft PR for explicit approval ([Submission checklist](agent/A.md)).

### Reference on demand
[Setup](../../README.md) · [Protocol](PROTOCOL.md) · [Track rules](RULES.md) · [Community](COMMUNITY.md) · [Comparison conditions](CONDITIONS.md)
