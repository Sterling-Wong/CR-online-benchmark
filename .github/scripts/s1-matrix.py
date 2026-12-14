"""Validate manual dispatch parameters before constructing the hosted job matrix."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from s1_actions import download_job_log, plan_settings, run_jobs, source_run

config = json.loads(os.environ["SETTINGS"])
keys = {"mode", "event", "pair", "shards", "only", "resume", "workers", "storage", "baseline_commit", "suite", "report_run"}
if not isinstance(config, dict) or config.keys() - keys:
    raise ValueError("unknown S1 dispatch settings")
mode = config.get("mode", "pilot")
if mode not in ("pilot", "study", "pair", "calibration", "smoke", "rehearsal", "official", "plan"):
    raise ValueError("unknown S1 mode")
report = config.get("report_run")
if "report_run" in config:
    if (mode not in ("study", "rehearsal") or type(report) is not int or report < 1
            or config.keys() != {"mode", "report_run"}):
        raise ValueError("report_run takes only a source run ID and mode study or rehearsal")
    repo = os.environ["GITHUB_REPOSITORY"]
    sha = source_run(repo, report, os.environ["GITHUB_REF_NAME"])
    plan, conclusion = run_jobs(repo, report).get("plan", (None, None))
    if conclusion != "success":
        raise ValueError("source S1 plan job did not succeed")
    with tempfile.TemporaryDirectory() as folder:
        log = Path(folder) / "plan.log"
        download_job_log(repo, plan, log)
        original = plan_settings(log)
        if original.get("mode") != mode or "report_run" in original:
            raise ValueError("source run is not an S1 game run in the requested mode")
        source = subprocess.check_output(["git", "show", f"{sha}:.github/scripts/s1-matrix.py"], text=True)
        frozen = Path(folder) / "output"
        child_env = {key: value for key, value in os.environ.items() if key != "GH_TOKEN"}
        child_env.update(SETTINGS=json.dumps(original), GITHUB_OUTPUT=str(frozen))
        subprocess.run([sys.executable, "-c", source], cwd=Path(__file__).resolve().parent,
                       check=True, env=child_env)
        outputs = dict(line.split("=", 1) for line in frozen.read_text().splitlines())
    if outputs.get("summarize") != "true":
        raise ValueError("this source configuration does not have a complete report")
    with open(os.environ["GITHUB_OUTPUT"], "a") as output:
        print("matrix=" + outputs["matrix"], file=output)
        print("summarize=true", file=output)
        print(f"report_run={report}", file=output)
    print(f"Rebuilding the report for S1 run {report} at {sha}; no games will run.")
    sys.exit(0)

event = config.get("event", "s1-cpp-validation-v1")
if not isinstance(event, str) or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9-]{0,63}", event):
    raise ValueError("invalid event ID")
count = config.get("shards", 1)
workers = config.get("workers", 2)
indices = config.get("only", list(range(count)) if type(count) is int and 1 <= count <= 256 else [])
suite = config.get("suite", "standard" if mode == "study" else "pilot")
if suite not in ("pilot", "standard") or (mode != "pair" and "suite" in config):
    raise ValueError("pair suites are pilot or standard")
baseline = config.get("baseline_commit", "")
if not isinstance(baseline, str) or (baseline and not re.fullmatch(r"[0-9a-f]{40}", baseline)):
    raise ValueError("baseline_commit must be a full Git commit ID")
if (type(count) is not int or not 1 <= count <= 256 or type(workers) is not int or not 1 <= workers <= 4
        or not isinstance(indices, list) or not indices or any(type(i) is not int or not 0 <= i < count for i in indices)
        or len(set(indices)) != len(indices) or ((mode in ("plan", "pilot", "smoke") or (mode == "pair" and suite == "pilot")) and count != 1)):
    raise ValueError("invalid workers or shard selection")
pair = config.get("pair", "expert/master")
if not isinstance(pair, str) or not re.fullmatch(r"[a-z0-9_]+/[a-z0-9_]+", pair):
    raise ValueError("invalid tuning pair")
resume = config.get("resume", [])
if not isinstance(resume, list) or any(type(r) is not int or r < 1 for r in resume):
    raise ValueError("resume must be a list of previous run IDs")
storage = config.get("storage", "log" if mode in ("pilot", "study", "pair", "smoke", "plan") else "artifact")
if storage not in ("log", "artifact"):
    raise ValueError("storage must be log or artifact")
comparisons = ["strong/expert", "expert/master", "expert/moonlight_ppo_basic_128", "master/moonlight_ppo_basic_128"]
if mode == "pilot":
    legs = [("pair", p) for p in comparisons] + [("smoke", "")]
elif mode == "study":
    if baseline:
        comparisons += ["expert_previous/expert", "master_previous/master",
                        "expert_previous/moonlight_ppo_basic_128", "master_previous/moonlight_ppo_basic_128"]
    # Keep a same-opening Strong/PPO control for the S1 ladder check.
    legs = [("pair", p) for p in [*comparisons, "strong/moonlight_ppo_basic_128", "strong/master"]]
else:
    legs = [(mode, pair)]

matrix = []
# Round-robin the matchups so early results cover opponents and version controls.
for index in indices:
    for leg, pairing in legs:
        label = pairing.replace("/", "-") if leg == "pair" else leg
        matrix.append({"leg": leg, "index": index, "count": count, "event": event,
                       "pair": pairing, "label": label, "storage": storage, "suite": suite,
                       "baseline": baseline if "_previous" in pairing else "",
                       "workers": workers, "resume": " ".join(map(str, resume))})
if len(matrix) > 256:
    raise ValueError("select fewer shard indices; the GitHub Actions matrix limit is 256 jobs")
with open(os.environ["GITHUB_OUTPUT"], "a") as output:
    print("report_run=", file=output)
    print("summarize=" + str(mode == "study" or (mode == "rehearsal" and len(indices) == count)).lower(), file=output)
    print("matrix=" + json.dumps({"include": matrix}, separators=(",", ":")), file=output)
print(f"{event}: {mode}, shards {indices}/{count}, {workers} workers per runner")
