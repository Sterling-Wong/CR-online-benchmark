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
from s1_actions import download_job_log, gh, run_jobs
from s1_ppo_comparison import write_comparison


def fetch_shards(root, rows, run):
    repo = os.environ["GITHUB_REPOSITORY"]
    jobs = run_jobs(repo, run)
    for row in rows:
        name = f"s1-{row['event']}-{row['label']}-{row['index']}-of-{row['count']}"
        directory = root / name
        directory.mkdir()
        bundle = directory / "evidence.tar.gz"
        key = f"{row['label']} · {row['index']}/{row['count']}"
        job_id, conclusion = jobs.get(key, (None, None))
        if conclusion != "success":
            raise ValueError(f"source shard did not succeed: {key}")
        if row["storage"] == "artifact":
            gh("run", "download", run, "-R", repo, "-n", name, "-D", str(directory))
        else:
            log_path = directory / "job.log"
            download_job_log(repo, job_id, log_path)
            with log_path.open("rb") as log:
                subprocess.run([sys.executable, "workspace/s1_evidence.py", name, bundle], stdin=log, check=True)
        with tarfile.open(bundle) as archive:
            archive.extractall(directory, filter="data")
        yield row, directory


def main():
    root = Path(os.environ["RUNNER_TEMP"]) / "s1-verified"
    result = root / "reports"
    result.mkdir(parents=True)
    rows = json.loads(os.environ["MATRIX"])["include"]
    report_run = os.environ.get("REPORT_RUN")
    run = report_run or os.environ["GITHUB_RUN_ID"]
    groups = defaultdict(list)
    for row, directory in fetch_shards(root, rows, run):
        groups[row["label"]].append((row, directory))
    with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as page:
        if report_run:
            print(f"已读取原运行 `{report_run}` 的分片回执，本次只重建报告。\n", file=page)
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
            versions = {}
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
                for name, digest in report["version_digests"].items():
                    if versions.setdefault(name, digest) != digest:
                        raise ValueError(f"study matchups used different versions of {name}")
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

    if rows[0]["leg"] == "pair":
        write_comparison(root, Path(os.environ["GITHUB_STEP_SUMMARY"]))


if __name__ == "__main__":
    main()
