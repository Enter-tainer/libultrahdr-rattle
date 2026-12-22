#!/usr/bin/env python3
"""Summarize and gate the pure-Rattle codec matrix raw log."""
import statistics
import sys

path, rounds_s, contents_s = sys.argv[1], sys.argv[2], sys.argv[3]
rounds = int(rounds_s)
contents = contents_s.split()

rows = {}
bad_err = []
for line in open(path):
    if not line.startswith("RUN "):
        continue
    p = line.split()
    if len(p) > 2 and p[2] == "ERR":
        bad_err.append(line.strip())
        continue
    if len(p) < 3 or p[2] != "ROW":
        continue
    kv = dict(t.split("=", 1) for t in p[3:] if "=" in t)
    key = (kv["op"], kv["profile"], kv["size"], kv["content"])
    rows.setdefault(key, []).append(kv)

if bad_err:
    print("ERROR lines:", len(bad_err))
    for e in bad_err[:10]:
        print(e)
    sys.exit(1)

fields = ["px", "iters", "bad", "len", "stream_len", "len_sum", "chk", "full", "valid"]
diffs = 0
missing = 0
ops = ["encode", "decode"]
profiles = ["gray", "420", "444", "422", "440"]
sizes = ["512x512", "2048x2048", "6000x5000"]
for c in contents:
    for sz in sizes:
        for op in ops:
            for prof in profiles:
                if op == "encode" and prof in ("422", "440"):
                    continue
                key = (op, prof, sz, c)
                if key not in rows:
                    missing += 1
                    print(f"MISSING {key}")
                    continue
                entries = rows[key]
                if len(entries) != rounds:
                    missing += 1
                    print(f"ROUND_COUNT {key} {len(entries)} != {rounds}")
                for f in fields:
                    vals = set(e.get(f) for e in entries)
                    if len(vals) != 1:
                        diffs += 1
                        print(f"FIELD_DIFF {key} {f} {sorted(vals)}")
                for e in entries:
                    if e.get("bad") != "0" or e.get("valid") != "1":
                        diffs += 1
                        print(f"GATE_FAIL {key} bad={e.get('bad')} valid={e.get('valid')}")

print(f"# raw={path} rounds={rounds} rows={len(rows)} field_diffs={diffs} missing={missing}")
print()
for c in contents:
    for sz in sizes:
        any_row = False
        for op in ops:
            for prof in profiles:
                key = (op, prof, sz, c)
                if key not in rows:
                    continue
                if not any_row:
                    print(f"## {c} content, {sz}, q90")
                    print("op       profile  min ns/px  med ns/px  min ms/img  med ms/img  n  len/stream  len_sum  chk  full  valid")
                    any_row = True
                entries = rows[key]
                ns_per_px = [float(e["ns_per_px"]) for e in entries]
                ms = [float(e["ns"]) / float(e["iters"]) / 1e6 for e in entries]
                e0 = entries[0]
                outlen = e0.get("stream_len", e0.get("len", "-"))
                print(f"{op:<8} {prof:<7} {min(ns_per_px):10.3f} {statistics.median(ns_per_px):9.3f} "
                      f"{min(ms):10.3f} {statistics.median(ms):10.3f} {len(entries):>3}  "
                      f"{outlen:>10} {e0.get('len_sum','-'):>8} {e0.get('chk','-'):>5} "
                      f"{e0.get('full','-'):>10} {e0.get('valid','-'):>2}")
        if any_row:
            print()

if diffs or missing:
    sys.exit(1)
