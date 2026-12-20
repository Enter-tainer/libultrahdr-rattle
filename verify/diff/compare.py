#!/usr/bin/env python3
"""Compare C++ and Rattle differential-test outputs.

Each line in both files is `TAG ID OUT token...`; float tokens are binary32
bit patterns in decimal.  Prints per-tag exact/mismatch counts, tolerance
statistics, and exits nonzero if any tag outside the known tolerance set has
a mismatch or if a tolerated mismatch exceeds its bound.
"""
import argparse
import collections
import math
import struct
import sys


def f32(bits):
    return struct.unpack("<f", struct.pack("<I", bits & 0xFFFFFFFF))[0]


def load(path):
    out = {}
    with open(path) as f:
        for ln, line in enumerate(f, 1):
            p = line.split()
            if len(p) < 4 or p[2] != "OUT":
                raise SystemExit(f"{path}:{ln}: malformed line")
            key = (p[0], int(p[1]))
            if key in out:
                raise SystemExit(f"{path}:{ln}: duplicate {key}")
            out[key] = p[3:]
    return out


# Mixed-precision libm paths in libultrahdr (unqualified <cmath> calls return
# double and promote adjacent float arithmetic).  All other tags require
# bit-exact equality.
TOLERANCE = {
    "APPLYSCALAR": ("float", 5e-5, 1e-12),
    "APPLYCOLOR": ("float", 2e-5, 1e-12),
    "GAINLUT": ("float", 1e-5, 1e-12),
    "TRANSFER": ("float", 2e-5, 1.0e-12),
    "ENCODEGAIN": ("u8", 1, 0),
}


def ordered_ulp(a, b):
    def oi(u):
        return -(u & 0x7FFFFFFF) if (u & 0x80000000) else u
    return abs(oi(a) - oi(b))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cpp")
    ap.add_argument("rattle")
    ap.add_argument("--summary")
    args = ap.parse_args()
    cpp = load(args.cpp)
    rat = load(args.rattle)

    lines = []
    def emit(s=""):
        print(s)
        lines.append(s)

    if set(cpp) != set(rat):
        emit(f"KEY MISMATCH: cpp-only={len(set(cpp)-set(rat))} rattle-only={len(set(rat)-set(cpp))}")
        sys.exit(1)

    by = collections.defaultdict(lambda: {
        "cases": 0, "exact_cases": 0, "mismatch_cases": 0,
        "tokens": 0, "mismatch_tokens": 0, "max_ulp": 0,
        "max_abs": 0.0, "max_rel": 0.0, "examples": [], "out_of_tol": 0,
        "u8_max_diff": 0,
    })
    for key in sorted(cpp):
        tag, cid = key
        a = cpp[key]
        b = rat[key]
        s = by[tag]
        s["cases"] += 1
        s["tokens"] += len(a)
        if a == b:
            s["exact_cases"] += 1
            continue
        s["mismatch_cases"] += 1
        if len(a) != len(b):
            s["out_of_tol"] += 1
            s["examples"].append((cid, "token-count", len(a), len(b)))
            continue
        tol = TOLERANCE.get(tag)
        for i, (x, y) in enumerate(zip(a, b)):
            if x == y:
                continue
            s["mismatch_tokens"] += 1
            ok = True
            detail = (x, y)
            if tol is None:
                ok = False
            elif tol[0] == "u8":
                d = abs(int(x) - int(y))
                s["u8_max_diff"] = max(s["u8_max_diff"], d)
                ok = d <= tol[1]
                detail = (x, y, f"u8diff={d}")
            else:
                if not (x.isdigit() and y.isdigit()):
                    ok = False
                else:
                    xi, yi = int(x), int(y)
                    fx, fy = f32(xi), f32(yi)
                    if math.isnan(fx) and math.isnan(fy):
                        pass
                    elif math.isnan(fx) or math.isnan(fy):
                        ok = False
                    else:
                        ulp = ordered_ulp(xi, yi)
                        ad = abs(fx - fy)
                        rd = ad / abs(fx) if fx != 0.0 else (0.0 if fy == 0.0 else math.inf)
                        s["max_ulp"] = max(s["max_ulp"], ulp)
                        s["max_abs"] = max(s["max_abs"], ad)
                        s["max_rel"] = max(s["max_rel"], rd)
                        ok = ad <= max(tol[2], tol[1] * abs(fx))
                        detail = (x, y, f"ulp={ulp} abs={ad:.6g} rel={rd:.3g}")
            if not ok:
                s["out_of_tol"] += 1
            if len(s["examples"]) < 3:
                s["examples"].append((cid, i) + (detail if isinstance(detail, tuple) else (detail,)))

    emit("tag                 cases exact mismatch   tokens  mtok  maxULP     maxAbs    maxRel   status")
    total_cases = total_exact = total_mismatch_cases = 0
    total_tokens = total_mismatch_tokens = 0
    failed = False
    for tag in sorted(by):
        s = by[tag]
        total_cases += s["cases"]
        total_exact += s["exact_cases"]
        total_mismatch_cases += s["mismatch_cases"]
        total_tokens += s["tokens"]
        total_mismatch_tokens += s["mismatch_tokens"]
        if s["mismatch_cases"] == 0:
            status = "EXACT"
        elif tag not in TOLERANCE:
            status = "FAIL"
            failed = True
        elif s["out_of_tol"] != 0:
            status = "FAIL-TOL"
            failed = True
        else:
            status = "WITHIN-TOL"
        emit(f"{tag:<18} {s['cases']:>5} {s['exact_cases']:>5} {s['mismatch_cases']:>8} "
             f"{s['tokens']:>8} {s['mismatch_tokens']:>5} {s['max_ulp']:>7} "
             f"{s['max_abs']:>11.6g} {s['max_rel']:>11.6g}   {status}")
    emit()
    emit(f"TOTAL cases={total_cases} exact={total_exact} mismatch_cases={total_mismatch_cases} "
         f"tokens={total_tokens} mismatch_tokens={total_mismatch_tokens}")
    emit(f"TOLERANCE tags: {', '.join(sorted(TOLERANCE))}")
    if args.summary:
        with open(args.summary, "w") as f:
            f.write("\n".join(lines) + "\n")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
