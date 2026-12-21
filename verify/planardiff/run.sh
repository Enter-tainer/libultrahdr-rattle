#!/usr/bin/env bash
# Reproduce the planar YUV / ICC / COM differential run.
# Usage: verify/planardiff/run.sh [RAW_OUT]
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
RAW=${1:-/home/mgt/.hermes/cache/scratch/planardiff_raw.txt}
mkdir -p "$(dirname "$RAW")"

(cd "$ROOT" && bazel build //verify/planardiff:planardiff --jobs="${BAZEL_JOBS:-1}")
"$ROOT/bazel-bin/verify/planardiff/planardiff" > "$RAW"

python3 - "$RAW" > "$ROOT/verify/planardiff/last_run_summary.txt" <<'PY'
import sys
lines = open(sys.argv[1]).read().splitlines()
print("# Planar YUV / ICC / COM differential summary (pure Rattle vs libjpeg shim)")
for line in lines:
    if line.startswith("SUMMARY ") or line.startswith("META ") or line.startswith("MULTICOM "):
        print(line)
PY
