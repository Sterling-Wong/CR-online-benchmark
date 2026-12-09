#!/usr/bin/env bash
# Publish a generated snapshot through the repository's ordinary main-branch review rules.
set -euo pipefail
branch=automation/benchmark-standings
base=${DEFAULT_BRANCH:?}
git fetch --no-tags origin "refs/heads/$base"
git checkout --detach FETCH_HEAD
cp -- "$1" LEADERBOARD.md
if git diff --quiet -- LEADERBOARD.md; then exit 0; fi
existing=$(git ls-remote --heads origin "refs/heads/$branch" | cut -f1)
git config user.name 'github-actions[bot]'
git config user.email '41898282+github-actions[bot]@users.noreply.github.com'
git add -- LEADERBOARD.md
git commit -m 'Refresh verified benchmark standings'
git push --force-with-lease="refs/heads/$branch:$existing" origin "HEAD:refs/heads/$branch"
pr=$(gh pr list --repo "$GITHUB_REPOSITORY" --base "$base" --head "$branch" --state open --json number --jq '.[0].number // empty')
if [[ -z $pr ]]; then
  pr=$(gh pr create --repo "$GITHUB_REPOSITORY" --head "$branch" --base "$base" \
    --title 'Refresh verified benchmark standings' --body 'Generated from the verified match archive.')
fi
# A normal merge honors protection. Required reviews stay pending for maintainers.
state=$(gh pr view "$pr" --repo "$GITHUB_REPOSITORY" --json reviewDecision --jq .reviewDecision)
if [[ $state == REVIEW_REQUIRED || $state == CHANGES_REQUESTED ]]; then
  echo "Standings PR is waiting for required review." >> "$GITHUB_STEP_SUMMARY"
else
  gh pr merge "$pr" --repo "$GITHUB_REPOSITORY" --squash --match-head-commit "$(git rev-parse HEAD)"
fi
