# Competition prompts

## A · Package and submit

Read README_en.md, RULES.md, PROTOCOL.md and COMMUNITY.md. Verify my GitHub login, season, track and license. Create a single submissions/<login>__<bot>/ directory following submissions/_example. Declare written_by, model, tool, based_on, description, method and all code/weight sources. Add deck.json or decks.json for S2. Run workspace/doctor.py, four-game workspace/check.py --smoke and workspace/challenge.py --fast, then a standard challenge. Report the exact commands, version and summary.md. Show me the diff and draft PR before publishing.

## B · Build a C++ bot

Use workspace/cpp/template.cpp, cr_arena.hpp and cards.hpp. Implement init and decide using public observations, legal placements and abilities. Stay within the 200 ms decision and 40 s per-seat budgets. Test both seats with the same seeds, inspect replays and compare opponent-specific results. Follow prompt A for submission.

## C · Train an ONNX policy

Use workspace/templates/onnx/train_example.py and VectorPublicEnv to sample seeded public observations from independent games. Train using your declared method, export the CPU ONNX model and compare its scores to the training implementation on identical input. For S2 you can route per-deck heads by the sorted IDs of your own eight cards. Keep startup within 30 s, each decision within 2 s and each seat within 75 s per game. Record data, seeds, model and asset provenance. Run the isolated four-game smoke and local strength estimate, then follow A.

## Common benchmark start

Use the same repository revision, season, track, training time, inference budget, available assets, baseline opponents and seed policy for each entrant. Record these conditions in CONDITIONS.md before starting. Return a runnable submission, source and weights, exact commands, summary and limitations.
