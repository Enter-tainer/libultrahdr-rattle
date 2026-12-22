#!/usr/bin/env python3
"""Gate and summarize a same-image size × q comparison sweep.

Parses RUN-prefixed UROW (UltraHDR) or QROW (plain JPEG) rows, verifies round
counts and non-timing fields, and writes one CSV row per (impl, size, q) with
encode and decode min/median ns/px, ms and throughput MP/s.
"""
import argparse
import csv
import os
import statistics
import sys

ap = argparse.ArgumentParser()
ap.add_argument("raw")
ap.add_argument("csv")
ap.add_argument("--row", required=True, choices=["UROW", "QROW"])
ap.add_argument("--kind", required=True)
ap.add_argument("--impls", default="rattle,cpp")
ap.add_argument("--sizes-csv", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "notes", "benchmatrix-sizes.csv"))
ap.add_argument("--rounds-map", required=True, help="size=rounds,size=rounds,...")
ap.add_argument("--qs", required=True)
args = ap.parse_args()

rounds_map = {}
for item in args.rounds_map.split(","):
    s, r = item.split("=")
    rounds_map[s] = int(r)
sizes = list(rounds_map.keys())
qs = args.qs.split(",")
impls = args.impls.split(",")

size_meta = {}
if os.path.exists(args.sizes_csv):
    for r in csv.DictReader(open(args.sizes_csv)):
        size_meta[r["size"]] = r

rows = {}
bad_err = []
for line in open(args.raw):
    if not line.startswith("RUN "):
        continue
    p = line.split()
    if len(p) > 2 and p[2] == "ERR":
        bad_err.append(line.strip())
        continue
    if len(p) < 3 or p[2] != args.row:
        continue
    kv = dict(t.split("=", 1) for t in p[3:] if "=" in t)
    key = (kv.get("impl", "rattle"), kv["op"], kv["size"], kv["q"])
    rows.setdefault(key, []).append(kv)

if bad_err:
    print("ERROR lines:", len(bad_err))
    for e in bad_err[:10]:
        print(e)
    sys.exit(1)

diffs = 0
missing = 0
out = []
for impl in impls:
    for sz in sizes:
        want = rounds_map[sz]
        for q in qs:
            ep = rows.get((impl, "encode", sz, q), [])
            dp = rows.get((impl, "decode", sz, q), [])
            if not ep or not dp:
                missing += 1
                print("MISSING", impl, sz, q)
                continue
            for label, entries in (("encode", ep), ("decode", dp)):
                if len(entries) != want:
                    missing += 1
                    print(f"ROUND_COUNT {impl} {label} {sz} q{q}: {len(entries)} != {want}")
                fields = ["px", "iters", "bad", "len_sum", "chk", "full", "valid"]
                if label == "encode":
                    fields.append("len")
                else:
                    fields.append("stream_len")
                for f in fields:
                    vals = set(e.get(f) for e in entries)
                    if len(vals) != 1:
                        diffs += 1
                        print("FIELD_DIFF", impl, label, sz, q, f, sorted(vals))
                for e in entries:
                    if e.get("bad") != "0" or e.get("valid") != "1":
                        diffs += 1
                        print("GATE_FAIL", impl, label, sz, q, e.get("bad"), e.get("valid"))
            if set(e.get("len") for e in ep) != set(e.get("stream_len") for e in dp):
                diffs += 1
                print("LEN_MISMATCH", impl, sz, q)
            ens = [float(e["ns_per_px"]) for e in ep]
            ems = [float(e["ns"]) / float(e["iters"]) / 1e6 for e in ep]
            dns = [float(e["ns_per_px"]) for e in dp]
            dms = [float(e["ns"]) / float(e["iters"]) / 1e6 for e in dp]
            e0, d0 = ep[0], dp[0]
            px = int(e0["px"])
            mp = px / 1e6
            out.append({
                "kind": args.kind, "impl": impl, "size": sz, "width": size_meta.get(sz, {}).get("width", ""),
                "height": size_meta.get(sz, {}).get("height", ""), "mp": f"{mp:.4f}",
                "q": q, "px": px, "content": e0.get("content", ""),
                "profile": e0.get("profile", ""), "rounds": len(ep),
                "enc_min_ns_px": f"{min(ens):.4f}", "enc_med_ns_px": f"{statistics.median(ens):.4f}",
                "enc_min_ms": f"{min(ems):.4f}", "enc_med_ms": f"{statistics.median(ems):.4f}",
                "dec_min_ns_px": f"{min(dns):.4f}", "dec_med_ns_px": f"{statistics.median(dns):.4f}",
                "dec_min_ms": f"{min(dms):.4f}", "dec_med_ms": f"{statistics.median(dms):.4f}",
                "enc_speed_med_mp_s": f"{1000.0 / statistics.median(ens):.4f}",
                "dec_speed_med_mp_s": f"{1000.0 / statistics.median(dns):.4f}",
                "stream_bytes": e0.get("len", ""),
                "enc_valid": e0["valid"], "dec_valid": d0["valid"],
            })

print("impl    size         mp      q   enc med ns/px  MP/s      dec med ns/px  MP/s      bytes   rounds")
for r in out:
    print(f"{r['impl']:<7} {r['size']:<11} {r['mp']:>7} {r['q']:>4}   {r['enc_med_ns_px']:>10}  {r['enc_speed_med_mp_s']:>8}   "
          f"{r['dec_med_ns_px']:>10}  {r['dec_speed_med_mp_s']:>8}   {r['stream_bytes']:>8}  {r['rounds']}")
print(f"# raw={args.raw} kind={args.kind} rows={len(out)} field_diffs={diffs} missing={missing}")
if out:
    os.makedirs(os.path.dirname(os.path.abspath(args.csv)), exist_ok=True)
    with open(args.csv, "w", newline="") as f:
        wr = csv.DictWriter(f, fieldnames=list(out[0].keys()))
        wr.writeheader()
        wr.writerows(out)
    print("wrote", args.csv)
if diffs or missing or not out:
    sys.exit(1)
