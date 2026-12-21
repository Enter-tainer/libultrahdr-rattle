#!/usr/bin/env bash
# Reproduce the end-to-end pure-Rattle JPEGR pipeline benchmark vs shim drivers
# (encrun/decrun) and C++ libultrahdr baseline.
# Usage: bench/purepipeline/run.sh [RAW_OUT]
# Runs the Bazel-built O3 Rattle harness and a g++-built C++ baseline,
# interleaved on one pinned core, ROUNDS times, then prints min/median values.
#
# Bazel build should be invoked through the repo convention when run by hand:
#   systemd-run --user --scope --collect --unit=b-purerunbench -p MemoryMin=10G \
#     bash -c 'cd <repo> && bazel build //bench/purepipeline:purepipeline_perf --jobs=1'
# Set SKIP_BUILD=1 to reuse existing binaries.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
DIR=$(cd "$(dirname "$0")" && pwd)
RAW=${1:-/home/mgt/.hermes/cache/scratch/purepipeline_raw.txt}
ROUNDS=${ROUNDS:-15}
CORE=${CORE:-5}
LIBDIR=${UHDR_LIBDIR:-/home/mgt/.hermes/cache/scratch/uhdr-build}
mkdir -p "$(dirname "$RAW")"
: > "$RAW"

if [[ "${SKIP_BUILD:-0}" != 1 ]]; then
    (cd "$ROOT" && bazel build //bench/purepipeline:purepipeline_perf --jobs="${BAZEL_JOBS:-1}")
fi
CPPBIN=${CPPBIN:-/home/mgt/.hermes/cache/scratch/purepipeline_cpp}
g++ -O3 -std=c++17 \
    -I /home/mgt/projects/libultrahdr -I "$ROOT/third_party/jpeg/include" \
    "$DIR/bench.cpp" "$LIBDIR/libuhdr.a" \
    -L/usr/lib/x86_64-linux-gnu -l:libjpeg.so.8 -lpthread -lm -o "$CPPBIN"

GENR=${GENR:-/home/mgt/.hermes/cache/scratch/purepipeline_genratios}
gcc -O2 -I "$ROOT/third_party/jpeg/include" "$DIR/genratios.c" \
    -L/usr/lib/x86_64-linux-gnu -l:libjpeg.so.8 -lm -o "$GENR"
FIXDIR=$(dirname "$RAW")
FIX422G="$FIXDIR/422_grad.jpg"
FIX422D="$FIXDIR/422_fill.jpg"
FIX440G="$FIXDIR/440_grad.jpg"
FIX440D="$FIXDIR/440_fill.jpg"
"$GENR" "$FIX422G" "$FIX422D" "$FIX440G" "$FIX440D"
REALSRC=${REALSRC:-}
REAL_ARGS=()
if [[ -n "$REALSRC" ]]; then
    GENREAL=${GENREAL:-/home/mgt/.hermes/cache/scratch/purepipeline_genreal}
    gcc -O2 -I "$ROOT/third_party/jpeg/include" "$DIR/genreal.c" \
        -L/usr/lib/x86_64-linux-gnu -l:libjpeg.so.8 -lm -o "$GENREAL"
    "$GENREAL" "$REALSRC" \
        "$FIXDIR/real420.jpg" "$FIXDIR/real444.jpg" \
        "$FIXDIR/real422.jpg" "$FIXDIR/real440.jpg"
    REAL_ARGS=("$FIXDIR/real420.jpg" "$FIXDIR/real444.jpg" "$FIXDIR/real422.jpg" "$FIXDIR/real440.jpg")
fi

O3="$ROOT/bazel-bin/bench/purepipeline/purepipeline_perf"

emit() {
    local tag=$1 exe=$2 round=$3
    if [[ "$exe" == "$O3" ]]; then
        taskset -c "$CORE" "$exe" "$FIX422G" "$FIX422D" "$FIX440G" "$FIX440D" "${REAL_ARGS[@]}" | sed "s/^/RUN $round TAG $tag /" >> "$RAW"
    else
        taskset -c "$CORE" "$exe" | sed "s/^/RUN $round TAG $tag /" >> "$RAW"
    fi
}

for r in $(seq 1 "$ROUNDS"); do
    case $((r % 2)) in
        0) emit o3 "$O3" "$r"; emit c "$CPPBIN" "$r" ;;
        1) emit c "$CPPBIN" "$r"; emit o3 "$O3" "$r" ;;
    esac
done

python3 - "$RAW" <<'PY'
import statistics
import sys

path = sys.argv[1]
e2e = {}
comp = {}
fixtures = {}
for line in open(path):
    p = line.split()
    if not p or p[0] != "RUN":
        continue
    tag = p[3]
    kind = p[4]
    kv = dict(t.split("=", 1) for t in p[6:] if "=" in t)
    if kind == "FIXTURE":
        fixtures[tag] = " ".join(p[4:])
        continue
    name = p[5]
    if kind == "E2E":
        e2e.setdefault((tag, name), []).append(float(kv["ns_per_px"]))
    elif kind == "COMP":
        comp.setdefault((tag, name), []).append(float(kv["ns_per_call"]))

print(f"# raw={path} TAG o3=Rattle O3 whole-program, c=C++ libultrahdr")
for tag, line in sorted(fixtures.items()):
    print(f"# {tag}: {line}")
print()
print("## End-to-end pipeline (512x512, s=8, q90; ns/px, ms/image = median ns/px * 262144 / 1e6)")
print("pipeline       build            min ns/px  med ns/px  med ms/img  n")
e2e_builds = {"o3": "Rattle O3", "c": "C++ libultrahdr"}
for name in ["enc_pure", "enc_pure_444", "enc_shim", "enc_cpp", "dec_pure", "dec_pure_444", "dec_shim", "dec_cpp"]:
    for tag in ["o3", "c"]:
        vals = e2e.get((tag, name))
        if not vals:
            continue
        med = statistics.median(vals)
        print(f"{name:<14} {e2e_builds[tag]:<16} {min(vals):9.3f} {med:9.3f} {med * 262144 / 1e6:10.3f} {len(vals):>3}")
    print()
print("## Component breakdown (ns per call; one call per 512x512 pipeline image; med ms = med ns/1e6)")
print("component        build            min ns/call  med ns/call  med ms  n")
blds = {"o3": "Rattle O3", "c": "C++ libultrahdr"}
for name in [
    "enc_prepare", "enc_imggen", "enc_color_pure", "enc_color_pure420", "enc_color_pure_fill", "enc_color_pure420_fill", "enc_gray_pure", "enc_finalize",
    "enc_color_shim", "enc_gray_shim",
    "dec_probe", "dec_color_pure", "dec_color_pure420", "dec_color_pure420_fill", "dec_color_pure_fill",
    "dec_color_pure422_grad", "dec_color_pure422_fill",
    "dec_color_pure440_grad", "dec_color_pure440_fill",
    "dec_color_pure420_real", "dec_color_pure444_real",
    "dec_color_pure422_real", "dec_color_pure440_real", "dec_gray_pure", "dec_apply",
    "dec_color_shim", "dec_color_shim_fill",
    "dec_color_shim422_grad", "dec_color_shim422_fill",
    "dec_color_shim440_grad", "dec_color_shim440_fill",
    "dec_color_shim420_real", "dec_color_shim444_real",
    "dec_color_shim422_real", "dec_color_shim440_real", "dec_gray_shim",
]:
    for tag in ["o3", "c"]:
        vals = comp.get((tag, name))
        if not vals:
            continue
        med = statistics.median(vals)
        print(f"{name:<16} {blds[tag]:<16} {min(vals):11.2f} {med:12.2f} {med / 1e6:8.3f} {len(vals):>3}")
PY
