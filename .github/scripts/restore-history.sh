#!/usr/bin/env bash
# Download only recognized public ledger bundles from the trusted history Release.
set -euo pipefail
scope=${1:-all}
ledger=${CR_BENCH_RUNTIME:?}
dest=$(mktemp -d "$RUNNER_TEMP/history.XXXXXX")
api="repos/$GITHUB_REPOSITORY/releases"
release_id=$(gh api "$api/tags/$HISTORY_RELEASE" --jq .id)
gh api --paginate "$api/$release_id/assets?per_page=100" --jq '.[] | [.name,.id,.state] | @tsv' > "$dest/assets"
opening=seasons/s1-preview/opening/index.json
wanted=""
if [[ $scope == all && -f $opening ]]; then
  sha=$(python3 -c 'import json, sys; print(json.load(sys.stdin)["bundle_sha256"])' < "$opening")
  [[ $sha =~ ^[0-9a-f]{64}$ ]]
  wanted="s1-opening-$sha.zip"
fi
while IFS=$'\t' read -r name asset state; do
  if [[ $name =~ ^s1-opening-[0-9a-f]{64}\.zip$ ]]; then
    if [[ $name == "$wanted" ]]; then
      [[ $asset =~ ^[1-9][0-9]*$ && $state == uploaded ]]
      gh api "$api/assets/$asset" -H 'Accept: application/octet-stream' > "$dest/$name"
      python3 -B -m referee.s1_opening restore --runtime "$ledger" --bundle "$dest/$name"
      wanted=""
    fi
    continue
  fi
  if [[ $name =~ ^pr-([1-9][0-9]*)-([0-9a-f]{40})(-(preview|merged))?\.zip$ ]]; then
    number=${BASH_REMATCH[1]} head=${BASH_REMATCH[2]} stage=${BASH_REMATCH[4]:-}
  else
    echo "Unexpected history filename" >&2; exit 1
  fi
  if [[ $scope == head && ( $number != "$PR_NUMBER" || $head != "$HEAD_SHA" ) ]]; then continue; fi
  [[ $asset =~ ^[1-9][0-9]*$ && $state == uploaded ]]
  gh api "$api/assets/$asset" -H 'Accept: application/octet-stream' > "$dest/$name"
  if [[ -n $stage ]]; then
    python3 -B -m referee.release restore --runtime "$ledger" --bundle "$dest/$name"
  else
    python3 -B -m referee.history restore --runtime "$ledger" --bundle "$dest/$name" --pr "$number" --head "$head" > /dev/null
  fi
done < "$dest/assets"
if [[ -n $wanted ]]; then
  echo "Missing approved history asset: $wanted" >&2
  exit 1
fi
