#!/usr/bin/env bash
set -euo pipefail
py="${CR_BENCH_PYTHON:-python3.12}"
stage="$RUNNER_TEMP/s1"
ledger="$stage/ledger"
out="$stage/export"
plan="$out/plan.json"
mkdir -p "$out" "$ledger"
shard="$INDEX/$COUNT"
name="s1-$EVENT-$LABEL-$INDEX-of-$COUNT"
case "$1" in
  restore)
    for run in $RESUME; do
      source_sha=$(gh api "repos/$GITHUB_REPOSITORY/actions/runs/$run" --jq .head_sha)
      if [[ "$source_sha" != "$GITHUB_SHA" ]]; then
        [[ "$LEG" == official ]]
        frozen="events/$EVENT/plan.json"
        jq -e --arg commit "$source_sha" --argjson run "$run" --arg event "$EVENT" \
          '.mode == "official" and .event == $event and .recovery.commit == $commit and .recovery.run == $run' \
          "$frozen" >/dev/null
        git merge-base --is-ancestor "$source_sha" "$GITHUB_SHA"
      fi
      # Partial runs list only their chosen matrix rows. Absence from that
      # list is different from an expected job returning damaged evidence.
      job="$LABEL · $shard"
      job_id=$(gh api --paginate "repos/$GITHUB_REPOSITORY/actions/runs/$run/jobs?per_page=100" \
        --jq '.jobs[] | [.id,.name] | @tsv' |
        awk -F '\t' -v wanted="$job" '{sub(/^.* \/ /, "", $2); if ($2 == wanted) print $1}')
      if [[ -z $job_id ]]; then
        echo "No $job job in run $run"
        continue
      fi
      [[ $job_id =~ ^[1-9][0-9]*$ ]]
      prior="$stage/restore-$run"
      mkdir -p "$prior"
      if ! gh run download "$run" -R "$GITHUB_REPOSITORY" -n "$name" -D "$prior"; then
        PYTHONPATH=.github/scripts python3 - "$GITHUB_REPOSITORY" "$job_id" "$prior/job.log" <<'PY'
from pathlib import Path
import sys
from s1_actions import download_job_log

download_job_log(sys.argv[1], sys.argv[2], Path(sys.argv[3]))
PY
        python3 workspace/s1_evidence.py "$name" "$prior/evidence.tar.gz" < "$prior/job.log"
      fi
      python3.12 -c 'import sys, tarfile; tarfile.open(sys.argv[1]).extractall(sys.argv[2], filter="data")' "$prior/evidence.tar.gz" "$prior"
      if [[ "$source_sha" != "$GITHUB_SHA" ]]; then
        git show "$source_sha:events/$EVENT/plan.json" | cmp - "$prior/plan.json"
        test "$(jq -r .plan_id "$prior/plan.json")" = "$(jq -r .recovery.plan_id "$frozen")"
        cp "$frozen" "$plan"
        "$py" -m referee.s1_event import --plan "$plan" --source "$prior" --runtime "$ledger"
      elif [[ -e "$prior/plan.json" ]]; then
        if [[ -e "$plan" ]]; then cmp "$plan" "$prior/plan.json"; else cp "$prior/plan.json" "$plan"; fi
        "$py" -m referee.s1_event import --plan "$plan" --source "$prior" --runtime "$ledger"
      else
        "$py" -m referee.s1_cloud copy --runtime "$prior" --output "$ledger"
      fi
    done
    ;;
  play|first-pair|recovery-check)
    cores=$(nproc)
    ram_workers=$(awk '/^MemAvailable:/ { print int($2 / 2097152) }' /proc/meminfo)
    (( WORKERS > cores )) && WORKERS=$cores
    (( WORKERS > ram_workers )) && WORKERS=$ram_workers
    (( WORKERS < 1 )) && WORKERS=1
    echo "Using $WORKERS workers on $cores CPUs"
    free -m
    case "$LEG" in
      pair|calibration)
        opts=()
        if [[ "$LEG" == pair ]]; then opts+=(--pair "$PAIR" --suite "$SUITE"); fi
        if [[ -n "$BASELINE" ]]; then opts+=(--baseline-commit "$BASELINE"); fi
        /usr/bin/time -v "$py" -u -m referee.s1_cloud play --event "$EVENT" "${opts[@]}" --shard "$shard" --workers "$WORKERS" --runtime "$ledger" --output "$out/summary.json"
        ;;
      *)
        entrants=()
        if [[ "$LEG" == official ]]; then
          frozen="events/$EVENT"
          if [[ -f "$plan" ]]; then cmp "$plan" "$frozen/plan.json"; fi
          cp "$frozen/plan.json" "$plan"
          jq -e --arg event "$EVENT" '.event == $event and .mode == "official"' "$plan" >/dev/null
          entrants+=(--entrants "$frozen/entrants")
        else
          mode="$LEG"
          bind=(--bind-environment)
          if [[ "$mode" == plan ]]; then mode=rehearsal; bind=(); fi
          "$py" -m referee.s1_event plan --mode "$mode" --event "$EVENT" "${bind[@]}" --output "$stage/plan.next.json"
          if [[ -f "$plan" ]]; then cmp "$plan" "$stage/plan.next.json"; fi
          cp "$stage/plan.next.json" "$plan"
        fi
        if [[ "$LEG" == plan ]]; then exit 0; fi
        evaluate=("$py" -u -m referee.s1_event evaluate --plan "$plan" --runtime "$ledger" --shard "$shard" --workers "$WORKERS" "${entrants[@]}")
        if [[ "$1" == recovery-check ]]; then
          # Verify that the first missing game can finish before scheduling the rest.
          if jq -e '.recovery != null' "$plan" >/dev/null; then
            find "$ledger/matches" -name receipt.json -print | sort > "$stage/before.txt"
            "${evaluate[@]}" --limit 1
            find "$ledger/matches" -name receipt.json -print | sort > "$stage/after.txt"
            while read -r receipt; do
              jq -e '.status == "completed" and .result.complete == true' "$receipt" >/dev/null
              jq -c '{match_id, game: .spec.competition.id, tick: .result.tick}' "$receipt"
            done < <(comm -13 "$stage/before.txt" "$stage/after.txt")
          fi
          exit 0
        fi
        if [[ "$1" == first-pair ]]; then
          "${evaluate[@]}" --limit 2
          test "$(find "$ledger/matches" -name receipt.json | wc -l)" -eq 2
          exit 0
        fi
        if [[ "$LEG" == smoke ]]; then
          "${evaluate[@]}" --limit 2
          # Start a fresh evaluator and require it to preserve the first sealed results.
          find "$ledger/matches" -name receipt.json -exec sha256sum {} + > "$stage/first.sha256"
          test -s "$stage/first.sha256"
        fi
        /usr/bin/time -v "${evaluate[@]}"
        if [[ -f "$stage/first.sha256" ]]; then sha256sum -c "$stage/first.sha256"; fi
        if [[ "$COUNT" == 1 && "$LEG" != official ]]; then
          "$py" -m referee.s1_event validate --plan "$plan" --runtime "$ledger"
          "$py" -m referee.s1_event publish --plan "$plan" --runtime "$ledger" --output "$out/site"
        fi
        ;;
    esac
    ;;
  export)
    if [[ -f "$plan" && "$LEG" != plan ]]; then
      "$py" -m referee.s1_event export --plan "$plan" --runtime "$ledger" --output "$out"
    else
      "$py" -m referee.s1_cloud copy --runtime "$ledger" --output "$out"
    fi
    tar -czf "$stage/evidence.tar.gz" -C "$out" .
    bytes=$(stat -c %s "$stage/evidence.tar.gz")
    games=$(find "$out" -name receipt.json | wc -l)
    echo "$name: $games verified receipts, $bytes compressed bytes" | tee -a "$GITHUB_STEP_SUMMARY"
    if [[ "$STORAGE" == log ]]; then
      python3 workspace/s1_evidence.py --emit "$name" "$stage/evidence.tar.gz"
    fi
    ;;
  *) exit 2 ;;
esac
