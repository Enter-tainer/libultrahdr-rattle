#!/usr/bin/env bash
# Reproduce the Rattle-vs-C++ differential test run.
# Usage: verify/diff/run.sh [OUT_DIR]
# Defaults to a scratch output directory; no system packages are installed.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${1:-/home/mgt/.hermes/cache/scratch/diff-run}
SRC=${LIBULTRAHDR_SRC:-/home/mgt/projects/libultrahdr}
BUILD=${UHDR_BUILD:-"$OUT/uhdr-build"}
JPEG_HDR="$ROOT/third_party/jpeg/include"
JPEG_LIB=/usr/lib/x86_64-linux-gnu/libjpeg.so.8
JOBS=${JOBS:-8}

mkdir -p "$OUT"
if [ ! -f "$BUILD/libuhdr.a" ]; then
  cmake -S "$SRC" -B "$BUILD" \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
    -DUHDR_BUILD_EXAMPLES=OFF -DUHDR_BUILD_TESTS=OFF \
    -DUHDR_ENABLE_HEIF=OFF -DUHDR_ENABLE_INSTALL=OFF -DUHDR_BUILD_DEPS=OFF \
    -DJPEG_INCLUDE_DIR="$JPEG_HDR" -DJPEG_LIBRARY="$JPEG_LIB"
  cmake --build "$BUILD" --target uhdr -j"$JOBS"
fi

g++ -O2 -std=c++17 -ffp-contract=off -fno-fast-math \
  -I"$SRC" -I"$SRC/lib/include" -I"$JPEG_HDR" \
  "$ROOT/verify/diff/cpp/diff.cpp" "$BUILD/libuhdr.a" \
  -L/usr/lib/x86_64-linux-gnu -l:libjpeg.so.8 -lpthread \
  -o "$OUT/diff_cpp"
"$OUT/diff_cpp" > "$OUT/cpp_out.tsv"

(cd "$ROOT" && bazel build //verify/diff:diff --jobs="${BAZEL_JOBS:-1}")
"$ROOT/bazel-bin/verify/diff/diff" > "$OUT/rattle_out.tsv"

python3 "$ROOT/verify/diff/compare.py" \
  "$OUT/cpp_out.tsv" "$OUT/rattle_out.tsv" \
  --summary "$OUT/summary.txt"
