#!/usr/bin/env bash
set -euo pipefail

archive="$RUNNER_TEMP/bot-image.tar.gz"
gh release download "$RUNTIME_RELEASE" --repo "$GITHUB_REPOSITORY" \
  --pattern bot-image.tar.gz --pattern SHA256SUMS --dir "$RUNNER_TEMP"
unset GH_TOKEN
read -r checksum filename < "$RUNNER_TEMP/SHA256SUMS"
[[ "$checksum" =~ ^[a-f0-9]{64}$ && "$filename" == bot-image.tar.gz ]]
actual=$(sha256sum "$archive")
test "${actual%% *}" = "$checksum"
docker load --input "$archive"
installed=$(python3.12 -Bc 'from referee.runner import official_image; print(official_image())')
docker tag "$installed" cr-benchmark-bot:s0
if [[ "${CR_BENCH_NEEDS_COMPILER:-true}" == true ]]; then
  docker build -f Dockerfile.compiler -t cr-benchmark-compiler:s0 .
fi

export JAVA_HOME="${JAVA_HOME_21_X64:?JDK 21 is required}"
export CR_ARENA_CRFORGE_RUNTIME="$RUNNER_TEMP/crforge"
venv="$RUNNER_TEMP/referee-venv"
python3.12 -m venv "$venv"
"$venv/bin/python" -m pip install -r engine/requirements.txt
"$venv/bin/python" -B -m engine.build --assets cdn
{
  echo "JAVA_HOME=$JAVA_HOME"
  echo "CR_ARENA_CRFORGE_RUNTIME=$CR_ARENA_CRFORGE_RUNTIME"
  echo "CR_BENCH_PYTHON=$venv/bin/python"
} >> "$GITHUB_ENV"
