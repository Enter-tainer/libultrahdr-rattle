#!/usr/bin/env bash
# Reproduce plain-JPEG encode/decode throughput vs image size × q:
# our pure-Rattle JPEG encoder/decoder vs the libjpeg-turbo 2.1.5 C++ baseline.
# Same downscaled gallery image bytes on both sides (4:2:0); interleaved
# pinned-core rounds; only encode/decode performance is measured.
set -euo pipefail
ulimit -s unlimited

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
DIR=$(cd "$(dirname "$0")" && pwd)
SCRATCH=${SCRATCH:-/home/mgt/.hermes/cache/scratch/benchmatrix_b3626a0}
RAW=${1:-"$SCRATCH/jpeg_size_q_raw.txt"}
CSV=${2:-"$ROOT/notes/benchmatrix-jpeg-size-q.csv"}
FIXDIR=${FIXDIR:-"$SCRATCH/sizes_fix"}
SRC=${REALSRC:-/home/mgt/.hermes/cache/scratch/benchfinal/gallery-primary.jpg}
CORE=${CORE:-5}
mkdir -p "$FIXDIR" "$(dirname "$RAW")"
: > "$RAW"

if [[ "${SKIP_BUILD:-0}" != 1 ]]; then
    systemd-run --user --scope --collect --unit=b-benchmatrixj -p MemoryMin=10G \
        bash -c "cd '$ROOT' && bazel build //bench/matrix:qperf --jobs=${BAZEL_JOBS:-1}"
fi
CPPBIN=${CPPBIN:-"$SCRATCH/jpeg_cpp"}
g++ -O3 -std=c++17 -I "$ROOT/third_party/jpeg/include" \
    "$DIR/jpeg_baseline.cpp" \
    -L/usr/lib/x86_64-linux-gnu -l:libjpeg.so.8 -lm -o "$CPPBIN"
python3 "$DIR/gen_sizes.py" --source "$SRC" --outdir "$FIXDIR" \
    --csv "$ROOT/notes/benchmatrix-sizes.csv" >/dev/null

BIN="$ROOT/bazel-bin/bench/matrix/qperf"
QS=(50 75 90 95 100)
SIZES=("448 672 15 5" "816 1224 15 5" "1152 1728 15 5" "1632 2448 7 3"
       "2304 3456 7 3" "3168 4752 5 2" "4472 6708 3 1")
CFG_W=(); CFG_H=(); CFG_R=(); CFG_IT=(); CFG_Q=(); CFG_SDR=()
RUNDESC=""
for sz in "${SIZES[@]}"; do
    set -- $sz
    w=$1; h=$2; rmax=$3; it=$4
    RUNDESC+="${w}x${h}=${rmax},"
    sdr="$FIXDIR/${w}x${h}_sdr.rgba"
    for q in "${QS[@]}"; do
        CFG_W+=("$w"); CFG_H+=("$h"); CFG_R+=("$rmax"); CFG_IT+=("$it"); CFG_Q+=("$q")
        CFG_SDR+=("$sdr")
    done
done
RUNDESC=${RUNDESC%,}
N=${#CFG_W[@]}
MAXR=15

emit() {
    local exe=$1 w=$2 h=$3 q=$4 it=$5 r=$6 sdr=$7
    if [[ "$exe" == "$BIN" ]]; then
        taskset -c "$CORE" "$exe" "$w" "$h" real "$q" "$it" "$r" "$sdr"
    else
        taskset -c "$CORE" "$exe" "$w" "$h" real "$q" "$it" "$r" "$sdr"
    fi
}

for r in $(seq 1 "$MAXR"); do
    off=$(( (r - 1) % N ))
    for k in $(seq 0 $((N - 1))); do
        i=$(( (off + k) % N ))
        if [[ "$r" -gt "${CFG_R[$i]}" ]]; then
            continue
        fi
        if (( (r + i) % 2 == 0 )); then
            emit "$BIN" "${CFG_W[$i]}" "${CFG_H[$i]}" "${CFG_Q[$i]}" "${CFG_IT[$i]}" "$r" "${CFG_SDR[$i]}" \
                | sed "s/^/RUN $r /" >> "$RAW"
            emit "$CPPBIN" "${CFG_W[$i]}" "${CFG_H[$i]}" "${CFG_Q[$i]}" "${CFG_IT[$i]}" "$r" "${CFG_SDR[$i]}" \
                | sed "s/^/RUN $r /" >> "$RAW"
        else
            emit "$CPPBIN" "${CFG_W[$i]}" "${CFG_H[$i]}" "${CFG_Q[$i]}" "${CFG_IT[$i]}" "$r" "${CFG_SDR[$i]}" \
                | sed "s/^/RUN $r /" >> "$RAW"
            emit "$BIN" "${CFG_W[$i]}" "${CFG_H[$i]}" "${CFG_Q[$i]}" "${CFG_IT[$i]}" "$r" "${CFG_SDR[$i]}" \
                | sed "s/^/RUN $r /" >> "$RAW"
        fi
    done
done

python3 "$DIR/summarize_compare.py" "$RAW" "$CSV" \
    --row QROW --kind jpeg --impls rattle,cpp \
    --rounds-map "$RUNDESC" --qs "50,75,90,95,100"
