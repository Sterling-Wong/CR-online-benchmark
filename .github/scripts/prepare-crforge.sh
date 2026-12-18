#!/usr/bin/env bash
# Build the locked distribution once, ahead of the ranked matrix, and verify cache hits.
set -euo pipefail
export JAVA_HOME="${JAVA_HOME_21_X64:?JDK 21 is required}"
export CR_ARENA_CRFORGE_RUNTIME="${RUNNER_TEMP:?}/crforge"
if [[ ! -f "$CR_ARENA_CRFORGE_RUNTIME/build.json" ]]; then
  log="$RUNNER_TEMP/crforge-build.log"
  for delay in 10 30 0; do
    if python3.12 -B -m engine.build --assets cdn 2>&1 | tee "$log"; then break; fi
    if [[ $delay == 0 ]] || ! grep -Eq 'status code (429|502|503|504)|HTTP Error (429|502|503|504)' "$log"; then
      exit 1
    fi
    sleep "$delay"
  done
fi
python3.12 -B -c 'from engine.runtime import distribution_path, runtime_identity; import json; print(json.dumps(runtime_identity(distribution_path()), sort_keys=True))'
