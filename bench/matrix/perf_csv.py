#!/usr/bin/env python3
"""Convert a matrix raw log into the CSV used by the performance chart."""
import argparse
import csv
import statistics
import sys

ap = argparse.ArgumentParser()
ap.add_argument("raw")
ap.add_argument("csv")
ap.add_argument("--rounds", type=int, default=15)
args = ap.parse_args()

rows = {}
for line in open(args.raw):
    if not line.startswith("RUN "):
        continue
    p = line.split()
    if len(p) < 3 or p[2] != "ROW":
        continue
    kv = dict(t.split("=", 1) for t in p[3:] if "=" in t)
    key = (kv["op"], kv["profile"], kv["size"], kv["content"])
    rows.setdefault(key, []).append(kv)

out = []
for (op, prof, size, content), entries in sorted(rows.items()):
    if len(entries) != args.rounds:
        sys.exit(f"{op} {prof} {size} {content}: {len(entries)} rounds != {args.rounds}")
    ns_px = [float(e["ns_per_px"]) for e in entries]
    ms = [float(e["ns"]) / float(e["iters"]) / 1e6 for e in entries]
    e0 = entries[0]
    out.append({
        "op": op, "profile": prof, "size": size, "content": content,
        "px": e0["px"], "iters": e0["iters"], "rounds": len(entries),
        "min_ns_px": f"{min(ns_px):.4f}",
        "med_ns_px": f"{statistics.median(ns_px):.4f}",
        "min_ms": f"{min(ms):.4f}",
        "med_ms": f"{statistics.median(ms):.4f}",
        "stream_bytes": e0.get("stream_len", e0.get("len", "")),
        "chk": e0["chk"], "full": e0["full"], "valid": e0["valid"],
    })

with open(args.csv, "w", newline="") as f:
    wr = csv.DictWriter(f, fieldnames=list(out[0].keys()))
    wr.writeheader()
    wr.writerows(out)
print(f"wrote {len(out)} rows to {args.csv}")
