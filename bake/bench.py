#!/usr/bin/env python3
"""Interleaved pinned-core benchmark: pure-Rattle bake CLI vs ultrahdr-bake.

Example (512x512 synthetic fixtures, 15 rounds, core 5):
  taskset -c 5 python3 bake/bench.py \
    --hdr /tmp/bake_fix/hdr_src.jpg --sdr /tmp/bake_fix/sdr.jpg \
    --mode explicit --rounds 15 --core 5 \
    --outdir /tmp/bake_fix/bench_out

Paths default to the reference binary in scratch; override with --ref / --ours.
Each round alternates which binary runs first; min/median wall ms are printed.
"""
import argparse
import os
import statistics
import subprocess
import time


def run_one(cmd, out):
    t0 = time.perf_counter()
    p = subprocess.run(cmd + ["-o", out], stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL)
    dt = time.perf_counter() - t0
    if p.returncode != 0:
        raise SystemExit(f"command failed rc={p.returncode}: {cmd}")
    return dt * 1000.0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--hdr", required=True)
    ap.add_argument("--sdr", required=True)
    ap.add_argument("--outdir", required=True)
    ap.add_argument("--rounds", type=int, default=15)
    ap.add_argument("--warmup", type=int, default=2)
    ap.add_argument("--mode", choices=["explicit", "positional"], default="explicit")
    ap.add_argument("--core", default=None, help="informational; wrap invocation with taskset")
    ap.add_argument(
        "--ours",
        default=os.path.join(
            os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
            "bazel-bin", "bake", "bake_cli",
        ),
    )
    ap.add_argument("--ref", default="/home/mgt/.hermes/cache/scratch/libultrahdr-rs-bake-ref/target/release/ultrahdr-bake")
    a = ap.parse_args()
    os.makedirs(a.outdir, exist_ok=True)
    if a.mode == "explicit":
        ocmd = [a.ours, "--hdr", a.hdr, "--sdr", a.sdr]
        rcmd = [a.ref, "--hdr", a.hdr, "--sdr", a.sdr]
    else:
        ocmd = [a.ours, a.sdr, a.hdr]
        rcmd = [a.ref, a.sdr, a.hdr]
    oout = os.path.join(a.outdir, "ours.jpg")
    rout = os.path.join(a.outdir, "ref.jpg")
    for _ in range(a.warmup):
        run_one(ocmd, oout)
        run_one(rcmd, rout)
    ts_o, ts_r = [], []
    for i in range(a.rounds):
        if i % 2 == 0:
            ts_o.append(run_one(ocmd, oout))
            ts_r.append(run_one(rcmd, rout))
        else:
            ts_r.append(run_one(rcmd, rout))
            ts_o.append(run_one(ocmd, oout))
    print(f"mode={a.mode} rounds={a.rounds} core={a.core}")
    print("ours min %.2f ms med %.2f ms" % (min(ts_o), statistics.median(ts_o)))
    print("ref  min %.2f ms med %.2f ms" % (min(ts_r), statistics.median(ts_r)))
    print("ratio med ref/ours %.3fx min %.3fx" %
          (statistics.median(ts_r) / statistics.median(ts_o),
           min(ts_r) / min(ts_o)))


if __name__ == "__main__":
    main()
