#!/usr/bin/env bash
# Launch a timed participant's client and its child processes from this checkout.
set -euo pipefail
if (( $# == 0 )); then
    echo '用法：bash workspace/participant.sh <Agent 命令或 bash> [参数...]' >&2
    exit 2
fi
cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
if [[ ! -x .venv/bin/python || -L .runtime || -L .runtime/tmp || -L .runtime/scratch ]]; then
    echo '需要已准备好的 .venv 和选手目录内独立的 .runtime、tmp、scratch 目录。' >&2
    exit 1
fi
mkdir -p -m 700 .runtime/tmp .runtime/scratch
export VIRTUAL_ENV="$PWD/.venv"
export PATH="$VIRTUAL_ENV/bin:$PATH"
export TMPDIR="$PWD/.runtime/tmp"
export TMP="$TMPDIR" TEMP="$TMPDIR" PYTHONDONTWRITEBYTECODE=1
unset PYTHONHOME CR_BENCH_RUNTIME
if [[ -x .runtime/jdk/bin/java ]]; then
    export JAVA_HOME="$PWD/.runtime/jdk"
    export PATH="$JAVA_HOME/bin:$PATH"
fi

# Mask the host's /tmp only in this process tree. Drop namespace capabilities
# before running the client. A failed mount must never start an unisolated run.
exec /usr/bin/unshare --map-current-user --mount --propagation private --keep-caps -- \
    /bin/bash -ec '
        /usr/bin/mount -in -t tmpfs -o mode=000,ro,nosuid,nodev,noexec,size=4k tmpfs /tmp
        exec /usr/bin/setpriv --no-new-privs --bounding-set=-all --inh-caps=-all --ambient-caps=-all -- "$@"
    ' participant "$@"
