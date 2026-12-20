#!/usr/bin/env bash
# Reproduce the gray-JPEG differential run.
# Usage: verify/diffgray/run.sh [RAW_OUT]
# Builds //verify/diffgray:diffgray (unproved harness), runs it, and writes a
# concise summary to verify/diffgray/last_run_summary.txt from the CASE lines.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
RAW=${1:-/home/mgt/.hermes/cache/scratch/diffgray_raw.txt}
mkdir -p "$(dirname "$RAW")"

(cd "$ROOT" && bazel build //verify/diffgray:diffgray --jobs="${BAZEL_JOBS:-1}")
"$ROOT/bazel-bin/verify/diffgray/diffgray" > "$RAW"

python3 - "$RAW" > "$ROOT/verify/diffgray/last_run_summary.txt" <<'PY'
import sys
from collections import defaultdict

lines = open(sys.argv[1]).read().splitlines()
cases = []
for line in lines:
    if not line.startswith("CASE "):
        continue
    parts = line.split()
    c = {"id": int(parts[1]), "size": parts[2]}
    for tok in parts[3:]:
        if "=" not in tok:
            continue
        k, v = tok.split("=", 1)
        try:
            c[k] = int(v)
        except ValueError:
            c[k] = v
    w, h = (int(x) for x in c["size"].split("x"))
    c["pixels"] = w * h
    cases.append(c)

bad = 0
for line in lines:
    if "NONE" in line and line.startswith("CASE "):
        bad += 1

def mean(vals):
    return sum(vals) / len(vals) if vals else 0.0

print("# Differential gray JPEG summary (pure Rattle encode/decode vs libjpeg shim)")
print(f"cases={len(cases)} pure_encode_none={bad}")
print(f"enc_pure_ok={sum(c['pure_len'] > 0 for c in cases)} enc_shim_ok={sum(c.get('shim_enc_code') == 0 for c in cases)}")
print()
print("## Encoder length distribution (bytes)")
print(f"pure: min={min(c['pure_len'] for c in cases)} max={max(c['pure_len'] for c in cases)} mean={mean([c['pure_len'] for c in cases]):.3f}")
print(f"shim: min={min(c['shim_len'] for c in cases)} max={max(c['shim_len'] for c in cases)} mean={mean([c['shim_len'] for c in cases]):.3f}")
print(f"length_equal={sum(c['pure_len'] == c['shim_len'] for c in cases)} shorter={sum(c['pure_len'] < c['shim_len'] for c in cases)} longer={sum(c['pure_len'] > c['shim_len'] for c in cases)} byte_identical={sum(c['same_bytes'] for c in cases)}")
print()
print("## Per quality")
print("q    cases  pure_min pure_max pure_mean shim_mean A_orig_max A_vs_S_max A_vs_S_exact B_exact parse_ok")
for q in sorted(set(c["q"] for c in cases)):
    cs = [c for c in cases if c["q"] == q]
    print(
        f"{q:<4} {len(cs):>5}  {min(c['pure_len'] for c in cs):>8} {max(c['pure_len'] for c in cs):>8} "
        f"{mean([c['pure_len'] for c in cs]):>9.3f} {mean([c['shim_len'] for c in cs]):>9.3f} "
        f"{max(c['A_orig_max'] for c in cs):>10} {max(c['A_vs_S_max'] for c in cs):>10} "
        f"{sum(c['A_vs_S_exact'] for c in cs):>11} {sum(c['B_exact'] for c in cs):>7} "
        f"{sum(c['parse_pure_ok'] and c['parse_shim_ok'] for c in cs):>8}"
    )
print()
print("## Per size")
print("size  cases  pixels  pure_max A_orig_max A_vs_S_max A_vs_S_exact B_exact")
for sz in sorted(set(c["size"] for c in cases), key=lambda s: int(s.split("x")[0]) * int(s.split("x")[1])):
    cs = [c for c in cases if c["size"] == sz]
    print(
        f"{sz:<5} {len(cs):>5}  {cs[0]['pixels']:>6}  {max(c['pure_len'] for c in cs):>8} "
        f"{max(c['A_orig_max'] for c in cs):>10} {max(c['A_vs_S_max'] for c in cs):>10} "
        f"{sum(c['A_vs_S_exact'] for c in cs):>11} {sum(c['B_exact'] for c in cs):>7}"
    )
print()
pix = sum(c["pixels"] for c in cases)
print("## A: pure encoder -> shim libjpeg decode")
print(f"shim_decode_pure_ok={sum(c['A_ok'] for c in cases)}/{len(cases)} dims_match_all={all(c['A_ok'] for c in cases)}")
print(f"pixels={pix} vs_original: total_abs_diff={sum(c['A_orig_sum'] for c in cases)} mean_abs={sum(c['A_orig_sum'] for c in cases)/pix:.4f} max_abs={max(c['A_orig_max'] for c in cases)} diff_pixels={sum(c['A_orig_diffpix'] for c in cases)}")
print(f"vs_shim_encode_decode: total_abs_diff={sum(c['A_vs_S_sum'] for c in cases)} mean_abs={sum(c['A_vs_S_sum'] for c in cases)/pix:.4f} max_abs={max(c['A_vs_S_max'] for c in cases)} diff_pixels={sum(c['A_vs_S_diffpix'] for c in cases)} exact_cases={sum(c['A_vs_S_exact'] for c in cases)}")
print()
print("## B: shim libjpeg encode -> pure decoder vs shim decode of same bytes")
print(f"pure_decode_shim_ok={sum(c['PS_ok'] for c in cases)}/{len(cases)} compare_cases={sum(c['B_exact'] for c in cases)} exact_cases={sum(c['B_exact'] for c in cases)}")
print(f"total_abs_diff={sum(c['B_sum'] for c in cases)} max_abs={max(c['B_max'] for c in cases)} diff_pixels={sum(c['B_diffpix'] for c in cases)}")
print(f"parser_pure_ok={sum(c['parse_pure_ok'] for c in cases)}/{len(cases)} parser_shim_ok={sum(c['parse_shim_ok'] for c in cases)}/{len(cases)}")
print()
print("## C: pure encoder -> pure decoder vs shim decode of same bytes")
print(f"pure_decode_ok={sum(c['PP_ok'] for c in cases)}/{len(cases)} exact_cases={sum(c['C_vs_A_exact'] for c in cases)}")
print(f"vs_shim: total_abs_diff={sum(c['C_vs_A_sum'] for c in cases)} max_abs={max(c['C_vs_A_max'] for c in cases)} diff_pixels={sum(c['C_vs_A_diffpix'] for c in cases)}")
print(f"vs_original: total_abs_diff={sum(c['PP_orig_sum'] for c in cases)} mean_abs={sum(c['PP_orig_sum'] for c in cases)/pix:.4f} max_abs={max(c['PP_orig_max'] for c in cases)} diff_pixels={sum(c['PP_orig_diffpix'] for c in cases)}")
print()
print("## Driver SUMMARY lines")
for line in lines:
    if line.startswith("SUMMARY "):
        print(line)
PY
