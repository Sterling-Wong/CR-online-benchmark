# CR Online Benchmark

Build a Clash Royale policy against the pinned CRForge 16.635.8 simulator. Both C++20 programs and Python/ONNX policies receive the same public seat observations. S1 uses 24 assigned decks. S2 accepts a single specialist deck or a five-deck duel lineup.

1. In Linux x86-64 or WSL2, use Python 3.12 and JDK 21. Run `python workspace/doctor.py` to inspect your tools, Docker daemon, runtime and images. Follow the [setup commands](../../README.md) to build CRForge and obtain the pinned assets.
2. Copy an [example package](../../submissions/_example/) into `submissions/<s1-or-s2>/<GitHub-login>__<bot-name>/`. Implement `init` and `decide` for C++ or load your ONNX policy on CPU. For model training install the referee requirements, the locked bot dependencies and `onnx==1.18.0` in your author environment. Run `python workspace/templates/onnx/train_example.py --output submissions/s1/alice__model` in a checkout with CRForge installed.
3. Run `python workspace/check.py submissions/s1/alice__model --author alice --smoke` for a symmetric four-game smoke test. Use `python workspace/challenge.py submissions/s1/alice__model --fast --workers 2` for a short estimate. For standard timed evaluations, wrap development with `python workspace/timer.py start/check/pause/resume/finish` to track active time and export `timeline.json` under `.runtime/timer/`. Use `--local` only with trusted programs. Inspect the per-opponent results, latency and summary.md.
4. Open a PR changing just your package. Include source and asset licenses, authorship metadata, test mode and results. Optional UTF-8 NOTES.md is limited to 64 KiB. In S2 update the same submission directory to replace a previous version on that track.
5. The approved head runs 144 S1 or 120 S2 games. The merged version reuses these receipts and completes 600 or 300 games. Ratings use Bradley–Terry with weak fixed at zero. The overall leaderboard averages an entrant’s two official season scores.

[Rules](RULES.md) · [Protocol](PROTOCOL.md) · [Agent prompts](AGENT_PROMPT_en.md) · [Leaderboard](../../LEADERBOARD.md)
