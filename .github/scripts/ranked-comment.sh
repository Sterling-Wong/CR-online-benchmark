#!/usr/bin/env bash
# Update only the marker comment authored by this workflow's GitHub Actions bot.
set -euo pipefail
api="repos/$GITHUB_REPOSITORY/issues/$PR_NUMBER/comments"
marker='<!-- cr-benchmark-ranked-summary -->'
comment=$(gh api --paginate "$api?per_page=100" --jq '.[] | select(.user.login == "github-actions[bot]" and (.body | startswith("<!-- cr-benchmark-ranked-summary -->"))) | .id' | head -n1)
body="$RUNNER_TEMP/comment.md"
{
  echo "$marker"
  echo "Commit \`$HEAD_SHA\`"
  cat -- "$1"
} > "$body"
if [[ -n $comment ]]; then
  gh api -X PATCH "repos/$GITHUB_REPOSITORY/issues/comments/$comment" -F "body=@$body" --silent
else
  gh api "$api" -F "body=@$body" --silent
fi
