# Competition prompts

Ask for the entrant’s starting point (new, existing package, or an existing ranked submission) and target seasons (one, several, or all open seasons). A new entrant follows B or C, then A. An existing package starts at A. For a previously ranked entry expanding into a new season, start at D, then A. Read the [S1 season card](agent/S1.md) or [S2 season card](agent/S2.md) for each target. All open seasons currently means S1 and S2. Submit one PR per season with the same login, slug and track for combined scoring.

## A · Package and submit

Read README_en.md, RULES.md, PROTOCOL.md and COMMUNITY.md. Verify my GitHub login, season, track and license. Create a single submissions/<season>/<login>__<bot>/ directory following submissions/_example. Declare written_by, model, tool, based_on, description, method and all code/weight sources. Add deck.json or decks.json for S2. Run workspace/doctor.py, four-game workspace/check.py --smoke and workspace/challenge.py --fast, then a standard challenge. Report the exact commands, version and summary.md. Show me the diff and draft PR before publishing.

## B · Build a C++ bot

Use workspace/cpp/template.cpp, cr_arena.hpp and cards.hpp. Implement init and decide using public observations, legal placements and abilities. Stay within the 200 ms decision and 40 s per-seat budgets. Test both seats with the same seeds, inspect replays and compare opponent-specific results. Follow prompt A for submission.

## C · Train an ONNX policy

Use workspace/templates/onnx/train_example.py and VectorPublicEnv to sample seeded public observations from independent games. Train using your declared method, export the CPU ONNX model and compare its scores to the training implementation on identical input. For S2 you can route per-deck heads by the sorted IDs of your own eight cards. Keep startup within 30 s, each decision within 2 s and each seat within 75 s per game. Record data, seeds, model and asset provenance. Run the isolated four-game smoke and local strength estimate, then follow A.

## D · Expand a ranked submission into another season

Copy the original entry into the target season using the same login, slug and track. Keep its license and previous commit in provenance. Include a legal lineup for S2, or use the fixed pool for S1. Run A from the target package and submit a separate PR. [Migration steps](agent/D.md)

## Common benchmark start

Use the same repository revision, season, track, training time, inference budget, available assets, baseline opponents and seed policy for each entrant. Record these conditions in CONDITIONS.md before starting. Return a runnable submission, source and weights, exact commands, summary and limitations.
