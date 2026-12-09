#!/usr/bin/env bash
set -euo pipefail
site=${1:?}
tag=cr-benchmark-finals-v1
api="repos/$GITHUB_REPOSITORY/releases"
temp=$(mktemp -d "$RUNNER_TEMP/finals.XXXXXXXX")
if id=$(gh api "$api/tags/$tag" --jq .id 2>"$temp/error"); then
  gh api --paginate "$api/$id/assets?per_page=100" --jq '.[] | [.name,.id] | @tsv' > "$temp/list"
  while IFS=$'\t' read -r name asset; do
    [[ $name =~ ^(s1-preview|s2-deckbuild)-[a-zA-Z0-9][a-zA-Z0-9_-]{0,63}\.zip$ ]]
    gh api "$api/assets/$asset" -H 'Accept: application/octet-stream' > "$temp/$name"
    python3 -B -m referee.finals_archive restore --bundle "$temp/$name" --site "$site"
  done < "$temp/list"
elif ! grep -q 'HTTP 404' "$temp/error"; then
  cat "$temp/error" >&2; exit 1
fi
python3 -B -m referee.finals_archive index --site "$site"
