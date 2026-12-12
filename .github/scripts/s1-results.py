"""Verify the completed matrix and put its scorecards on the Actions run page."""
from collections import defaultdict
import json
import os
from pathlib import Path
import subprocess
import sys
import tarfile

from referee import records, s1_cloud, s1_event
from referee.s1_event_plan import read_plan


def gh(*args, **kwargs):
    return subprocess.run(["gh", *args], check=True, **kwargs)


def fetch_shards(root, rows):
    repo, run = os.environ["GITHUB_REPOSITORY"], os.environ["GITHUB_RUN_ID"]
    names = gh("api", "--paginate", f"repos/{repo}/actions/runs/{run}/jobs?per_page=100",
               "--jq", '.jobs[] | [.id,.name] | @tsv', capture_output=True, text=True).stdout
    job_ids = {}
    for line in names.splitlines():
        job_id, name = line.split("\t", 1)
        job_ids[name.rsplit(" / ", 1)[-1]] = job_id
    for row in rows:
        name = f"s1-{row['event']}-{row['label']}-{row['index']}-of-{row['count']}"
        directory = root / name
        directory.mkdir()
        bundle = directory / "evidence.tar.gz"
        if row["storage"] == "artifact":
            gh("run", "download", run, "-R", repo, "-n", name, "-D", str(directory))
        else:
            key = f"{row['label']} · {row['index']}/{row['count']}"
            with (directory / "job.log").open("w+b") as log:
                gh("api", f"repos/{repo}/actions/jobs/{job_ids[key]}/logs", stdout=log)
                log.seek(0)
                subprocess.run([sys.executable, "workspace/s1_evidence.py", name, bundle], stdin=log, check=True)
        with tarfile.open(bundle) as archive:
            archive.extractall(directory, filter="data")
        yield row, directory


def main():
    root = Path(os.environ["RUNNER_TEMP"]) / "s1-verified"
    result = root / "reports"
    result.mkdir(parents=True)
    rows = json.loads(os.environ["MATRIX"])["include"]
    groups = defaultdict(list)
    for row, directory in fetch_shards(root, rows):
        groups[row["label"]].append((row, directory))
    with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as page:
        if rows[0]["leg"] == "rehearsal":
            plan = None
            for _, directory in groups["rehearsal"]:
                candidate = read_plan(directory / "plan.json")
                if plan is not None and plan != candidate:
                    raise ValueError("shards belong to different rehearsal plans")
                plan = candidate
                s1_event.copy_ledger(plan, directory, root / "ledger")
            path = s1_event.publish(plan, root / "ledger", result)
            report = json.loads((path / "ranking.json").read_bytes())
            print(f"三人彩排完成 **{report['event_games']}** 局。", file=page)
            print("| 夹具 | 联合 BT | 故障 | 超时 |\n|---|---:|---:|---:|", file=page)
            for row in report["ranking"]:
                rating = f"{row['joint_bt']['rating']:.1f}" if row["joint_bt"] else "未定标"
                print(f"| {row['name']} | {rating} | {row['results']['faults']} | {row['results']['timeouts']} |", file=page)
        else:
            if len({r["index"] for r in rows}) < rows[0]["count"]:
                print("本轮仅汇总选定分片。逐卡组结果用于筛选候选版本，每组标准赛程为 144 局。\n", file=page)
            print("| 左方 / 右方 | 左胜 | 和 | 右胜 | 覆盖卡组 | 左 / 右达五成卡组数 | 左 / 右 P95 (ms) | 双方超时 / 故障 |\n|---|---:|---:|---:|---:|---:|---:|---:|", file=page)
            environments = set()
            for label, shards in groups.items():
                ledger = root / ("ledger-" + label)
                for row, directory in shards:
                    s1_cloud.copy_ledger(directory, ledger)
                path = result / f"{label}.json"
                command = [sys.executable, "-m", "referee.s1_cloud", "analyze", "--suite", row["suite"],
                           "--pair", row["pair"], "--event", row["event"], "--runtime", ledger, "--output", path]
                if len(shards) < row["count"]:
                    command.append("--allow-partial")
                if row["baseline"]:
                    command += ["--baseline-commit", row["baseline"]]
                subprocess.run(command, check=True)
                report = json.loads(path.read_bytes())
                environments.add(records.digest(report["environment"]))
                if len(environments) > 1:
                    raise ValueError("study matchups used different environments")
                left, right = row["pair"].split("/")
                expected_pairs = s1_cloud.trial_jobs({left: left, right: right}, row["pair"], row["event"], suite=row["suite"])
                expected_missing = {opts["competition"]["schedule_id"] for *_, opts in expected_pairs}
                for settings, _ in shards:
                    shard = f"{settings['index']}/{settings['count']}"
                    expected_missing.difference_update(opts["competition"]["schedule_id"] for *_, opts in
                                                       s1_cloud.partition(expected_pairs, shard))
                if set(report["missing_schedule_ids"]) != expected_missing:
                    raise ValueError("receipts differ from the selected study shards")
                decks = report["deck_results"]
                coverage = " / ".join(str(sum(d["score"] * 2 >= d["games"] for d in decks[a + "/" + b].values()))
                                      for a, b in ((left, right), (right, left)))
                score = report["matchups"]["/".join(sorted((left, right)))]
                wins, losses = (score.get(k, 0) for k in (("win", "loss") if left < right else ("loss", "win")))
                timing = report["decision_timings"]
                p95 = " / ".join(f"{timing[n]['p95_us'] / 1000:.2f}" for n in (left, right) if n in timing)
                print(f"| {left} / {right} | {wins} | {score.get('draw', 0)} | {losses} | {len(report['decks_covered'])} | {coverage} | {p95} | {sum(report['timeouts'].values())} / {sum(report['bot_faults'].values())} |", file=page)


if __name__ == "__main__":
    main()
