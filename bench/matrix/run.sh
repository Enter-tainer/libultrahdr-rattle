#!/usr/bin/env bash
# Clean pure-Rattle codec encode/decode matrix benchmark.
# Usage: bench/matrix/run.sh [RAW_OUT]
#
# Builds the O3 whole-program pure-Rattle harness (unless SKIP_BUILD=1),
# generates deterministic 4:2:2/4:4:0 decode fixtures ahead of timing, then runs
# 15 interleaved pinned-core rounds over sizes x profiles x content, rotating
# config and row order.  Only the pure-Rattle codec is inside the timed loop.
set -euo pipefail
ulimit -s unlimited

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
DIR=$(cd "$(dirname "$0")" && pwd)
RAW=${1:-/home/mgt/.hermes/cache/scratch/matrix_raw.txt}
ROUNDS=${ROUNDS:-15}
CORE=${CORE:-5}
REALSRC=${REALSRC:-/home/mgt/.hermes/cache/scratch/benchfinal/gallery-primary.jpg}
mkdir -p "$(dirname "$RAW")"
FIXDIR="$(dirname "$RAW")/matrix_fix"
mkdir -p "$FIXDIR"
: > "$RAW"

if [[ "${SKIP_BUILD:-0}" != 1 ]]; then
    (cd "$ROOT" && bazel build //bench/matrix:matrix_perf --jobs="${BAZEL_JOBS:-1}")
fi

BIN="$ROOT/bazel-bin/bench/matrix/matrix_perf"
GEN=${GEN:-/home/mgt/.hermes/cache/scratch/matrix_gen_fixtures}
gcc -O3 -Wall -Wextra -I "$ROOT/third_party/jpeg/include" \
    "$DIR/gen_fixtures.c" \
    -L/usr/lib/x86_64-linux-gnu -l:libjpeg.so.8 -lm -o "$GEN"

SIZES=("512 512" "2048 2048" "6000 5000")
CONTENTS=("grad" "dense")
if [[ -f "$REALSRC" ]]; then
    CONTENTS+=("real")
else
    echo "NOTE real source missing at $REALSRC; real-photo rows skipped" >&2
fi

CFG_W=(); CFG_H=(); CFG_C=(); CFG_IT=(); CFG_RRAW=(); CFG_422=(); CFG_440=()
for sz in "${SIZES[@]}"; do
    set -- $sz
    w=$1; h=$2
    iters=5
    [[ "$w" == 2048 ]] && iters=3
    [[ "$w" == 6000 ]] && iters=2
    for content in "${CONTENTS[@]}"; do
        f422="$FIXDIR/${w}x${h}_${content}_422.jpg"
        f440="$FIXDIR/${w}x${h}_${content}_440.jpg"
        rawreal="-"
        src="-"
        if [[ "$content" == real ]]; then
            rawreal="$FIXDIR/${w}x${h}_real_rgba.raw"
            src="$REALSRC"
        fi
        "$GEN" "$w" "$h" "$content" "$f422" "$f440" "$rawreal" "$src"
        CFG_W+=("$w"); CFG_H+=("$h"); CFG_C+=("$content"); CFG_IT+=("$iters")
        CFG_RRAW+=("$rawreal"); CFG_422+=("$f422"); CFG_440+=("$f440")
    done
done

N=${#CFG_W[@]}
for r in $(seq 1 "$ROUNDS"); do
    off=$(( (r - 1) % N ))
    for k in $(seq 0 $((N - 1))); do
        i=$(( (off + k) % N ))
        taskset -c "$CORE" "$BIN" \
            "${CFG_W[$i]}" "${CFG_H[$i]}" "${CFG_C[$i]}" "${CFG_IT[$i]}" "$r" \
            "${CFG_RRAW[$i]}" "${CFG_422[$i]}" "${CFG_440[$i]}" \
            | sed "s/^/RUN $r /" >> "$RAW"
    done
done

python3 "$DIR/summarize.py" "$RAW" "$ROUNDS" "${CONTENTS[*]}"
