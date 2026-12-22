#!/usr/bin/env bash
# Reproduce the pure-Rattle JPEG codec benchmark vs the libjpeg C shim.
# Usage: bench/purejpeg/run.sh [RAW_OUT]
# Runs the Bazel-built O3 and dev Rattle harnesses and a gcc-built C harness
# (shim + direct libjpeg), interleaved on one pinned core, ROUNDS times, then
# prints min/median ns_per_px per kernel.
#
# Bazel build should be invoked through the repo convention when run by hand:
#   systemd-run --user --scope --collect --unit=b-pureperf -p MemoryMin=10G \
#     bash -c 'cd <repo> && bazel build //bench/purejpeg:purejpeg_perf \
#       //bench/purejpeg:purejpeg_perf_dev --jobs=1'
# Set SKIP_BUILD=1 to reuse existing binaries.
set -euo pipefail
# The dev build's recursive decode path needs an unlimited stack for 512x512
# gradient decode (otherwise it trap-crashes); O3 is unaffected.
ulimit -s unlimited

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
DIR=$(cd "$(dirname "$0")" && pwd)
RAW=${1:-/home/mgt/.hermes/cache/scratch/purejpeg_raw.txt}
ROUNDS=${ROUNDS:-15}
CORE=${CORE:-5}
mkdir -p "$(dirname "$RAW")"
: > "$RAW"

if [[ "${SKIP_BUILD:-0}" != 1 ]]; then
    (cd "$ROOT" && bazel build //bench/purejpeg:purejpeg_perf //bench/purejpeg:purejpeg_perf_dev --jobs="${BAZEL_JOBS:-1}")
fi
CBIN=${CBIN:-/home/mgt/.hermes/cache/scratch/purejpeg_bench_c}
gcc -O3 -Wall -Wextra -I "$ROOT/third_party/jpeg/include" \
    "$DIR/bench.c" "$ROOT/shim/codec.c" \
    -L/usr/lib/x86_64-linux-gnu -l:libjpeg.so.8 -lm -o "$CBIN"
FIXDIR=$(dirname "$RAW")
GENGRAY=${GENGRAY:-/home/mgt/.hermes/cache/scratch/purejpeg_gen_gray}
gcc -O2 -I "$ROOT/third_party/jpeg/include" "$DIR/gen_gray.c" \
    -L/usr/lib/x86_64-linux-gnu -l:libjpeg.so.8 -lm -o "$GENGRAY"
GFIX_ARGS=()
REALSRC=${REALSRC:-/home/mgt/.hermes/cache/scratch/benchfinal/gallery-primary.jpg}
if [[ -f "$REALSRC" ]]; then
    "$GENGRAY" "$FIXDIR/gray_grad.jpg" "$FIXDIR/gray_dense.jpg" "$FIXDIR/gray_real.jpg" "$REALSRC"
else
    "$GENGRAY" "$FIXDIR/gray_grad.jpg" "$FIXDIR/gray_dense.jpg" "$FIXDIR/gray_real.jpg"
fi
GFIX_ARGS=("$FIXDIR/gray_grad.jpg" "$FIXDIR/gray_dense.jpg" "$FIXDIR/gray_real.jpg")

O3="$ROOT/bazel-bin/bench/purejpeg/purejpeg_perf"
DEV="$ROOT/bazel-bin/bench/purejpeg/purejpeg_perf_dev"

emit() {
    local tag=$1 exe=$2 round=$3
    taskset -c "$CORE" "$exe" "${GFIX_ARGS[@]}" | sed "s/^/RUN $round TAG $tag /" >> "$RAW"
}

for r in $(seq 1 "$ROUNDS"); do
    case $((r % 3)) in
        0) emit o3 "$O3" "$r"; emit c "$CBIN" "$r"; emit dev "$DEV" "$r" ;;
        1) emit c "$CBIN" "$r"; emit dev "$DEV" "$r"; emit o3 "$O3" "$r" ;;
        2) emit dev "$DEV" "$r"; emit o3 "$O3" "$r"; emit c "$CBIN" "$r" ;;
    esac
done

python3 - "$RAW" <<'PY'
import statistics
import sys

path = sys.argv[1]
runs = {}
fixtures = {}
micro = {}
for line in open(path):
    p = line.split()
    if not p or p[0] != "RUN":
        continue
    tag = p[3]
    kind = p[4]
    if kind == "FIXTURE":
        fixtures[tag] = " ".join(p[4:])
        continue
    if kind == "KERNEL":
        name = p[5]
        kv = dict(t.split("=", 1) for t in p[6:] if "=" in t)
        runs.setdefault((tag, name), []).append(float(kv["ns_per_px"]))
    elif kind == "MICRO":
        name = p[5]
        kv = dict(t.split("=", 1) for t in p[6:] if "=" in t)
        micro.setdefault((tag, name), []).append(float(kv["ns_per_call"]))

order = [
    ("dec_gray_pure", "dec_gray_shim", "dec_gray_shimc", "dec_gray_libjpeg"),
    ("dec_gray_pure_grad", "dec_gray_shim_grad", "dec_gray_shimc_grad", "dec_gray_libjpeg_grad"),
    ("dec_gray_pure_dense", "dec_gray_shim_dense", "dec_gray_shimc_dense", "dec_gray_libjpeg_dense"),
    ("dec_gray_pure_real", "dec_gray_shim_real", "dec_gray_shimc_real", "dec_gray_libjpeg_real"),
    ("dec_color_pure", "dec_color_shim", "dec_color_shimc", "dec_color_libjpeg"),
    ("enc_gray_pure", "enc_gray_shim", "enc_gray_shimc", "enc_gray_libjpeg"),
    ("enc_color_pure", "enc_color_shim", "enc_color_shimc", "enc_color_libjpeg"),
]
print(f"# raw={path} TAG o3=Rattle O3 whole-program, dev=default dev build, c=C harness")
for tag, line in fixtures.items():
    print(f"# {tag}: {line}")
print()
print("## Codec kernels (512x512, q90; ns/px; ms/image = median ns/px * 262144 / 1e6)")
print("kernel                     build     min ns/px  med ns/px  med ms/img  n")
def row(name, build, tag):
    vals = runs.get((tag, name))
    if not vals:
        return
    med = statistics.median(vals)
    print(f"{name:<26} {build:<9} {min(vals):9.3f} {med:9.3f} {med * 262144 / 1e6:10.3f} {len(vals):>3}")
for pure, shim, shimc, libjpeg in order:
    row(pure, "Rattle O3", "o3")
    row(pure, "Rattle dev", "dev")
    row(shim, "Rattle O3", "o3")
    row(shim, "Rattle dev", "dev")
    row(shimc, "C shim", "c")
    row(libjpeg, "C libjpeg", "c")
    print()
    if pure == "dec_color_pure":
        row("dec_color_pure_fill", "Rattle O3", "o3")
        row("dec_color_pure_grad", "Rattle O3", "o3")
        row("dec_color_pure_grad_lj", "Rattle O3", "o3")
        row("dec_color_shim_grad", "Rattle O3", "o3")
        row("dec_color_shim_grad", "C shim", "c")
        print()
    if pure == "enc_color_pure":
        row("enc_color420_pure", "Rattle O3", "o3")
        row("enc_color420_pure", "Rattle dev", "dev")
        row("enc_color_pure_grad", "Rattle O3", "o3")
        row("enc_color420_pure_grad", "Rattle O3", "o3")
        print()
print("## Component micro-kernels (ns per call; deriv ns/px assumes one call per")
print("## pixel for quantize_safe/rgb_to_ycbcr/ycbcr_to_rgb and 4096 blocks per")
print("## 262144-px image (=1/64 ns/px per block) for fdct/idct_islow)")
print("kernel                     build     min ns/call  med ns/call  deriv ns/px  n")
deriv = {
    "fdct": 4096 / 262144,
    "ifdct_islow": 4096 / 262144,
    "idct_islow": 4096 / 262144,
    "quantize_safe": 1.0,
    "rgb_to_ycbcr": 1.0,
    "ycbcr_to_rgb": 1.0,
    "huff_encode_symbol": 1.0,
    "huff_put": 1.0,
    "put_bits": 1.0,
    "level_shift": 1.0,
    "huff_decode_fast": 1.0,
    "huff_decode_slow": 1.0,
}
for name in ["fdct", "ifdct_islow", "idct_islow", "quantize_safe", "rgb_to_ycbcr", "ycbcr_to_rgb", "huff_encode_symbol", "huff_decode_fast", "huff_decode_slow", "huff_put", "put_bits", "level_shift"]:
    for tag, build in [("o3", "Rattle O3"), ("dev", "Rattle dev")]:
        vals = micro.get((tag, name))
        if not vals:
            continue
        med = statistics.median(vals)
        print(f"{name:<26} {build:<9} {min(vals):12.2f} {med:13.2f} {med * deriv[name]:10.3f} {len(vals):>3}")
PY
