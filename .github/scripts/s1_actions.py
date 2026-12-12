"""Read checksummed S1 evidence from trusted Actions jobs without displaying logs."""

import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time


def gh(*args, **kwargs):
    return subprocess.run(["gh", *args], check=True, **kwargs)


def api(*args):
    # A file download already retries via curl. Retry the read-only Actions
    # metadata as well so a transient API gateway failure does not lose a report.
    for attempt in range(3):
        response = subprocess.run(["gh", "api", *args], capture_output=True, text=True)
        if response.returncode == 0:
            return response.stdout
        if attempt < 2:
            time.sleep(1 << attempt)
    sys.stderr.write(response.stderr)
    response.check_returncode()


def run_jobs(repo, run):
    output = api("--paginate", f"repos/{repo}/actions/runs/{run}/jobs?per_page=100",
                 "--jq", '.jobs[] | [.id,.name,.conclusion] | @tsv')
    jobs = {}
    for line in output.splitlines():
        job_id, name, conclusion = line.split("\t", 2)
        label = name.rsplit(" / ", 1)[-1]
        if label in jobs:
            raise ValueError(f"duplicate Actions job name: {label}")
        jobs[label] = job_id, conclusion
    return jobs


def download_job_log(repo, job_id, destination: Path):
    token = os.environ["GH_TOKEN"]
    if not re.fullmatch(r"[a-zA-Z0-9_.-]+", token):
        raise ValueError("invalid Actions token syntax")
    endpoint = os.environ.get("GITHUB_API_URL", "https://api.github.com")
    # Keep terminal escapes in the file and the token out of argv. curl drops
    # Authorization on a cross-host redirect unless --location-trusted is set.
    subprocess.run(
        ["curl", "--config", "-", "--location", "--max-redirs", "4", "--retry", "3",
         "--fail", "--silent", "--show-error", "--max-time", "180", "--proto", "=https",
         "--proto-redir", "=https", "--output", str(destination),
         f"{endpoint}/repos/{repo}/actions/jobs/{job_id}/logs"],
        input=f'header = "Authorization: Bearer {token}"\n',
        text=True, check=True,
    )


def source_run(repo, run, branch):
    info = json.loads(api(f"repos/{repo}/actions/runs/{run}"))
    if (info.get("id") != run or info.get("event") != "workflow_dispatch"
            or info.get("status") != "completed" or info.get("head_branch") != branch
            or (info.get("repository") or {}).get("full_name") != repo
            or (info.get("head_repository") or {}).get("full_name") != repo
            or info.get("path") not in (".github/workflows/preview.yml", ".github/workflows/s1-benchmark.yml")):
        raise ValueError("report_run must be a completed S1 workflow_dispatch on this repository and branch")
    sha = info.get("head_sha", "")
    if not re.fullmatch(r"[0-9a-f]{40}", sha):
        raise ValueError("source workflow has no full commit SHA")
    subprocess.run(["git", "merge-base", "--is-ancestor", sha, "HEAD"], check=True)
    return sha


def plan_settings(log: Path):
    # Actions prefixes every log line with its own timestamp, including lines
    # from a formatted JSON input. Read the matrix step's SETTINGS environment.
    lines = [re.sub(r"^\ufeff?\S+Z ", "", line) for line in log.read_text(errors="replace").splitlines()]
    settings = []
    for i, line in enumerate(lines):
        if line.startswith("  SETTINGS: "):
            raw = "\n".join([line.removeprefix("  SETTINGS: "), *lines[i + 1:]])
            config, _ = json.JSONDecoder().raw_decode(raw.lstrip())
            settings.append(config)
    if len(settings) != 1 or not isinstance(settings[0], dict):
        raise ValueError("source plan did not log exactly one S1 settings object")
    return settings[0]
