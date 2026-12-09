#!/usr/bin/env bash
set -euo pipefail

archive="$RUNNER_TEMP/bot-image.tar.gz"
gh release download "$RUNTIME_RELEASE" --repo "$GITHUB_REPOSITORY" \
  --pattern bot-image.tar.gz --pattern SHA256SUMS --dir "$RUNNER_TEMP"
gh release download s0-ppo-basic-128-v1 --repo "$GITHUB_REPOSITORY" \
  --pattern moonlight-ppo-basic-128-onnx-cpu.tar.gz --dir "$RUNNER_TEMP"
model="$RUNNER_TEMP/moonlight-ppo-basic-128-onnx-cpu.tar.gz"
echo "f8614087df5dfbfe8337e7b64ba31da371333fcaaf81909321e4959bd86cfe95  $model" | sha256sum -c -
tar -xzf "$model" -C bots/moonlight_ppo_basic_128
unset GH_TOKEN
read -r checksum filename < "$RUNNER_TEMP/SHA256SUMS"
[[ "$checksum" =~ ^[a-f0-9]{64}$ && "$filename" == bot-image.tar.gz ]]
actual=$(sha256sum "$archive")
test "${actual%% *}" = "$checksum"
docker load --input "$archive"
installed=$(python3.12 -Bc 'from referee.runner import official_image; print(official_image())')
docker tag "$installed" cr-benchmark-bot:s1
if [[ "${CR_BENCH_NEEDS_COMPILER:-true}" == true ]]; then
  docker build -f Dockerfile.compiler -t cr-benchmark-compiler:s1 .
fi

export JAVA_HOME="${JAVA_HOME_21_X64:?JDK 21 is required}"
export CR_ARENA_CRFORGE_RUNTIME="$RUNNER_TEMP/crforge"
venv="$RUNNER_TEMP/referee-venv"
python3.12 -m venv "$venv"
"$venv/bin/python" -m pip install -r engine/requirements.txt
if [[ ! -f "$CR_ARENA_CRFORGE_RUNTIME/build.json" ]]; then
  "$venv/bin/python" -B -m engine.build --assets cdn
fi
"$venv/bin/python" -B -c 'from engine.runtime import distribution_path, runtime_identity; runtime_identity(distribution_path())'
{
  echo "JAVA_HOME=$JAVA_HOME"
  echo "CR_ARENA_CRFORGE_RUNTIME=$CR_ARENA_CRFORGE_RUNTIME"
  echo "CR_BENCH_PYTHON=$venv/bin/python"
} >> "$GITHUB_ENV"
