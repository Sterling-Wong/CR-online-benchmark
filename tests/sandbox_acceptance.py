"""Compare whole-match transcripts, record bot faults, then kill and resume a supervisor."""
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from referee.evaluate import evaluate
from referee.packages import directory
from referee.records import ROOT, RUNTIME, publish, read_receipt


def inputs():
    return [(directory(ROOT / "bots" / name), {}) for name in ("weak", "mid")]


def interrupted_match(runtime):
    args = [sys.executable, "-B", "-m", "tests.sandbox_acceptance", "one-match"]
    env = {**os.environ, "CR_BENCH_RUNTIME": str(runtime)}
    process = subprocess.Popen(args, cwd=ROOT, env=env)
    try:
        deadline = time.monotonic() + 60
        while time.monotonic() < deadline:
            if process.poll() is not None:
                raise RuntimeError("supervisor exited before interruption")
            if any(p.stat().st_size > 0 for p in runtime.glob("matches/*/attempt-*/decisions.jsonl")):
                break
            time.sleep(.05)
        else:
            raise RuntimeError("no decision to interrupt")
    finally:
        process.kill()
        process.wait()
    assert not list(runtime.glob("matches/*/receipt.json"))
    subprocess.run(args, cwd=ROOT, env=env, check=True)
    subprocess.run(args, cwd=ROOT, env=env, check=True)
    receipt, = runtime.glob("matches/*/receipt.json")
    assert read_receipt(receipt)["status"] == "completed"
    attempts = sorted(receipt.parent.glob("attempt-*/status.json"))
    assert [json.loads(p.read_bytes())["status"] for p in attempts] == ["interrupted", "completed"]
    return receipt.parent.name


def main():
    if sys.argv[1:] == ["one-match"]:
        evaluate(inputs(), ["p01","p02"], 41)
        return
    RUNTIME.mkdir(parents=True, exist_ok=True)
    runtime = Path(tempfile.mkdtemp(prefix="sandbox-acceptance-", dir=RUNTIME))
    template = directory(ROOT / "tests/fixtures/legacy_rule")
    pair = [(template, {}), (template, {})]
    local = evaluate(pair, ["p01","p02"], 1, local=True, runtime=runtime)
    isolated = evaluate(pair, ["p01","p02"], 1, runtime=runtime)
    assert local["result"] == isolated["result"]
    assert local["transcript_sha256"] == isolated["transcript_sha256"]
    print("same public views, actions and engine acknowledgments:", isolated["transcript_sha256"],
          isolated["result"], flush=True)
    for suffix, code in [("loop", "while True: pass"), ("bad", "print('broken', flush=True)\nraise SystemExit"),
                          ("memory", "blocks=[]\nwhile True: blocks.append(bytearray(16*1024**2))")]:
        files = pair[0][0].copy()
        files["bot.py"] = ("from cr_benchmark import serve\ndef decide(obs):\n" +
                           "\n".join("    " + line for line in code.splitlines()) + "\nserve(decide)\n").encode()
        result = evaluate([(files, {}), pair[1]], ["p01","p02"], 1, runtime=runtime)
        expected = {"loop":"timeout_limit","bad":"invalid_json","memory":"out_of_memory"}[suffix]
        assert result["fault"]["seat"] == 0 and result["fault"]["code"] == expected, result
        print(expected, result["match_id"], flush=True)
    publish(runtime, runtime / "site")
    print("resumed", interrupted_match(runtime / "restart"))
    print(runtime)


if __name__ == "__main__":
    main()
