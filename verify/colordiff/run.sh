#!/usr/bin/env bash
# Reproduce the colour-JPEG differential run.
# Usage: verify/colordiff/run.sh [RAW_OUT]
# Builds //verify/colordiff:colordiff (unproved harness), runs it, and writes a
# concise summary to verify/colordiff/last_run_summary.txt from the CASE lines.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
RAW=${1:-/home/mgt/.hermes/cache/scratch/colordiff_raw.txt}
mkdir -p "$(dirname "$RAW")"

(cd "$ROOT" && bazel build //verify/colordiff:colordiff --jobs="${BAZEL_JOBS:-1}")
"$ROOT/bazel-bin/verify/colordiff/colordiff" > "$RAW"

python3 - "$RAW" > "$ROOT/verify/colordiff/last_run_summary.txt" <<'PY'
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

def mean(vals):
    return sum(vals) / len(vals) if vals else 0.0

print("# Differential colour JPEG summary (pure Rattle encode/decode vs libjpeg shim)")
print(f"cases={len(cases)} pure_encode_none={sum('pure_len' not in c for c in cases)}")
print(f"pure_enc_ok={sum(c.get('pure_len', 0) > 0 for c in cases)} "
      f"shim420_ok={sum(c.get('shim420_code') == 0 for c in cases)} "
      f"shim444_ok={sum(c.get('shim444_code') == 0 for c in cases)}")
print()
print("## Encoder length distribution (bytes)")
for tag, pref in (("pure", "pure"), ("libjpeg444", "lj444"), ("libjpeg420", "lj420")):
    lens = [c[f"{pref}_len"] for c in cases if c.get(f"{pref}_len", 0) > 0]
    print(f"{tag}: min={min(lens)} max={max(lens)} mean={mean(lens):.3f} count={len(lens)}")
print(f"pure_vs_libjpeg444: equal={sum(c.get('eq444', 0) for c in cases)} "
      f"shorter={sum(c.get('short444', 0) for c in cases)} "
      f"longer={sum(c.get('long444', 0) for c in cases)} "
      f"byte_identical={sum(c.get('same_bytes444', 0) for c in cases)}")
print()
print("## A: shim libjpeg encode -> pure decoder vs shim decode (expect byte-exact)")
print(f"A420: shim_dec_ok={sum(c.get('s420_dec_ok', 0) for c in cases)}/{len(cases)} "
      f"pure_ok={sum(c.get('a420_pure_ok', 0) for c in cases)}/{len(cases)} "
      f"cmp={sum(c.get('a420_cmp', 0) for c in cases)} "
      f"exact={sum(c.get('a420_exact', 0) for c in cases)} "
      f"sum={sum(c.get('a420_sum', 0) for c in cases)} "
      f"max={max((c.get('a420_max', 0) for c in cases), default=0)} "
      f"diffbytes={sum(c.get('a420_diffbytes', 0) for c in cases)}")
print(f"A444: shim_dec_ok={sum(c.get('s444_dec_ok', 0) for c in cases)}/{len(cases)} "
      f"pure_ok={sum(c.get('a444_pure_ok', 0) for c in cases)}/{len(cases)} "
      f"cmp={sum(c.get('a444_cmp', 0) for c in cases)} "
      f"exact={sum(c.get('a444_exact', 0) for c in cases)} "
      f"sum={sum(c.get('a444_sum', 0) for c in cases)} "
      f"max={max((c.get('a444_max', 0) for c in cases), default=0)} "
      f"diffbytes={sum(c.get('a444_diffbytes', 0) for c in cases)}")
print()
print("## B: pure encode (4:4:4) -> shim decode + pure decode, tolerance metrics")
pix = sum(c["pixels"] for c in cases)
print(f"pure_shim_dec_ok={sum(c.get('ps_ok', 0) for c in cases)}/{len(cases)} "
      f"pure_dec_ok={sum(c.get('pp_ok', 0) for c in cases)}/{len(cases)}")
print(f"vs_original(3ch): sum={sum(c.get('borig_sum', 0) for c in cases)} "
      f"mean={sum(c.get('borig_sum', 0) for c in cases)/(pix*3):.4f} "
      f"max={max((c.get('borig_max', 0) for c in cases), default=0)} "
      f"diffpix={sum(c.get('borig_diffpix', 0) for c in cases)}")
print(f"vs_libjpeg444(3ch): cmp={sum(c.get('b444_cmp', 0) for c in cases)} "
      f"exact_cases={sum(c.get('b444_exact', 0) for c in cases)} "
      f"sum={sum(c.get('b444_sum', 0) for c in cases)} "
      f"mean={sum(c.get('b444_sum', 0) for c in cases)/(pix*3):.4f} "
      f"max={max((c.get('b444_max', 0) for c in cases), default=0)} "
      f"diffpix={sum(c.get('b444_diffpix', 0) for c in cases)}")
print(f"vs_libjpeg420(3ch): cmp={sum(c.get('b420_cmp', 0) for c in cases)} "
      f"sum={sum(c.get('b420_sum', 0) for c in cases)} "
      f"mean={sum(c.get('b420_sum', 0) for c in cases)/(pix*3):.4f} "
      f"max={max((c.get('b420_max', 0) for c in cases), default=0)}")
print()
print("## Per quality")
print("q    cases  pure_min pure_max pure_mean lj444_mean A420_exact A444_exact B_vs_lj444_max B_vs_lj444_exact parse_ok")
for q in sorted(set(c["q"] for c in cases)):
    cs = [c for c in cases if c["q"] == q]
    print(
        f"{q:<4} {len(cs):>5}  {min(c['pure_len'] for c in cs):>8} "
        f"{max(c['pure_len'] for c in cs):>8} {mean([c['pure_len'] for c in cs]):>10.3f} "
        f"{mean([c['lj444_len'] for c in cs]):>10.3f} "
        f"{sum(c['a420_exact'] for c in cs):>10} {sum(c['a444_exact'] for c in cs):>10} "
        f"{max(c['b444_max'] for c in cs):>14} {sum(c['b444_exact'] for c in cs):>17} "
        f"{sum(c['parse_pure_ok'] and c['parse_s420_ok'] and c['parse_s444_ok'] for c in cs):>8}"
    )
print()
print("## Per size")
print("size  cases pixels pure_max lj444_mean borig_max b444_max b444_exact A420_exact A444_exact")
for sz in sorted(set(c["size"] for c in cases),
                 key=lambda s: int(s.split("x")[0]) * int(s.split("x")[1])):
    cs = [c for c in cases if c["size"] == sz]
    print(
        f"{sz:<5} {len(cs):>5} {cs[0]['pixels']:>6} {max(c['pure_len'] for c in cs):>8} "
        f"{mean([c['lj444_len'] for c in cs]):>10.3f} {max(c['borig_max'] for c in cs):>9} "
        f"{max(c['b444_max'] for c in cs):>8} {sum(c['b444_exact'] for c in cs):>10} "
        f"{sum(c['a420_exact'] for c in cs):>10} {sum(c['a444_exact'] for c in cs):>10}"
    )
print()
print("## Per pattern")
print("pat       cases pure_mean lj444_mean borig_max b444_max b444_sum b444_exact")
for pat in sorted(set(c["pat"] for c in cases)):
    cs = [c for c in cases if c["pat"] == pat]
    print(
        f"{pat:<9} {len(cs):>5} {mean([c['pure_len'] for c in cs]):>9.3f} "
        f"{mean([c['lj444_len'] for c in cs]):>9.3f} {max(c['borig_max'] for c in cs):>9} "
        f"{max(c['b444_max'] for c in cs):>8} {sum(c['b444_sum'] for c in cs):>8} "
        f"{sum(c['b444_exact'] for c in cs):>10}"
    )
print()
print("## C: pure encode -> pure decode self-consistency & parser validity")
print(f"pure_decode_ok={sum(c.get('pp_ok', 0) for c in cases)}/{len(cases)} "
      f"cmp_vs_shim={sum(c.get('pp_cmp', 0) for c in cases)} "
      f"exact_cases={sum(c.get('pp_exact', 0) for c in cases)} "
      f"sum={sum(c.get('pp_sum', 0) for c in cases)} "
      f"max={max((c.get('pp_max', 0) for c in cases), default=0)} "
      f"diffbytes={sum(c.get('pp_diffbytes', 0) for c in cases)}")
print(f"pure_roundtrip_vs_orig(3ch): sum={sum(c.get('pp_orig_sum', 0) for c in cases)} "
      f"mean={sum(c.get('pp_orig_sum', 0) for c in cases)/(pix*3):.4f} "
      f"max={max((c.get('pp_orig_max', 0) for c in cases), default=0)} "
      f"diffpix={sum(c.get('pp_orig_diffpix', 0) for c in cases)}")
print(f"parser_pure_ok={sum(c.get('parse_pure_ok', 0) for c in cases)}/{len(cases)} "
      f"parser_shim420_ok={sum(c.get('parse_s420_ok', 0) for c in cases)}/{len(cases)} "
      f"parser_shim444_ok={sum(c.get('parse_s444_ok', 0) for c in cases)}/{len(cases)}")
print()
print("## Driver SUMMARY lines")
for line in lines:
    if line.startswith("SUMMARY "):
        print(line)
PY
