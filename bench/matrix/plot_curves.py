#!/usr/bin/env python3
"""Draw the four public benchmark figures from committed CSV data.

Outputs (docs/assets/), one figure per operation and comparison:
  uhdr-encode-vs-cpp.svg
  uhdr-decode-vs-cpp.svg
  jpeg-encode-vs-libjpeg-turbo.svg
  jpeg-decode-vs-libjpeg-turbo.svg

Each figure: x = image size in MP (same downscaled photo), y = speed in MP/s
(higher is better), series = q × implementation.  Markers are 15/7/5/3-round
interleaved pinned-core medians; bars span median to best round sample.
No quality metrics are read or drawn.
"""
import csv
import math
import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT_DIR = os.path.join(ROOT, "docs", "assets")
UHDR_CSV = os.path.join(ROOT, "notes", "benchmatrix-uhdr-size-q.csv")
JPEG_CSV = os.path.join(ROOT, "notes", "benchmatrix-jpeg-size-q.csv")

Q_COL = {
    "50": "#1a7f37",
    "75": "#0969da",
    "90": "#bf8700",
    "95": "#cf222e",
    "100": "#8250df",
}
IMPL_STYLE = {
    "rattle": {"name": "Rattle (ours)", "dash": "", "shape": "circle", "label": "ours"},
    "cpp": {"name": "C++ baseline", "dash": ' stroke-dasharray="5,3"', "shape": "square", "label": "C++"},
}


def esc(s):
    return str(s).replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def marker(shape, cx, cy, r, fill, stroke):
    if shape == "circle":
        return f'<circle cx="{cx:.1f}" cy="{cy:.1f}" r="{r:.1f}" fill="{fill}" stroke="{stroke}" stroke-width="1.2"/>'
    return f'<rect x="{cx-r:.1f}" y="{cy-r:.1f}" width="{2*r:.1f}" height="{2*r:.1f}" fill="{fill}" stroke="{stroke}" stroke-width="1.2"/>'


def nice_ticks(lo, hi, n=5):
    span = hi - lo
    if span <= 0:
        return [lo], 1.0
    raw = span / max(1, n - 1)
    mag = 10 ** math.floor(math.log10(raw))
    step = mag
    for m in (1, 2, 2.5, 5, 10):
        step = m * mag
        if span / step <= n + 1:
            break
    start = math.ceil(lo / step) * step
    ticks = []
    v = start
    while v <= hi + 1e-9:
        ticks.append(round(v, 10))
        v += step
    return ticks, step


def fmt_mp(mp):
    if mp >= 10:
        return f"{mp:.0f}"
    if mp >= 2:
        return f"{mp:.1f}"
    return f"{mp:.2f}"


def draw_figure(rows, out_name, op, title, subtitle, caption_lines, impl_names):
    W, H = 1060, 620
    # data per (impl, q), sorted by MP
    series = {}
    pref = "enc" if op == "encode" else "dec"
    for r in rows:
        key = (r["impl"], r["q"])
        mp = float(r["mp"])
        med = float(r[f"{pref}_med_ns_px"])
        mn = float(r[f"{pref}_min_ns_px"])
        rounds = r["rounds"]
        series.setdefault(key, []).append({
            "mp": mp, "size": r["size"], "q": r["q"],
            "speed": 1000.0 / med, "best": 1000.0 / mn,
            "med_ns": med, "min_ns": mn, "bytes": r["stream_bytes"], "rounds": rounds,
        })
    for v in series.values():
        v.sort(key=lambda p: p["mp"])
    mps = sorted({p["mp"] for v in series.values() for p in v})
    speeds = [p["speed"] for v in series.values() for p in v]
    bests = [p["best"] for v in series.values() for p in v]
    xmin, xmax = min(mps), max(mps)
    # log x domain padded
    lx0 = math.log10(xmin) - 0.08
    lx1 = math.log10(xmax) + 0.06
    ymin = 0.0
    ymax_raw = max(bests) * 1.16
    yticks, ystep = nice_ticks(0.0, ymax_raw, 5)
    ymax = max(yticks[-1], ymax_raw)

    px0, px1 = 72, W - 36
    py0, py1 = 144, H - 168

    def xpix(mp):
        return px0 + (math.log10(mp) - lx0) / (lx1 - lx0) * (px1 - px0)

    def ypix(v):
        return py1 - (v / ymax) * (py1 - py0)

    s = []
    s.append(f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" role="img" aria-labelledby="title desc">')
    s.append(f'<title id="title">{esc(title)}</title>')
    s.append(f'<desc id="desc">{esc(subtitle)} Scatter/lines of median throughput in MP/s against image size in megapixels for quality settings and implementations; higher is better.</desc>')
    s.append(f'<rect width="{W}" height="{H}" fill="#ffffff"/>')
    s.append('<style>text{font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Helvetica,Arial,sans-serif;fill:#24292f}.muted{fill:#57606a}.small{font-size:10px}.axis{font-size:11px}.legend{font-size:11px}.caption{font-size:10px}</style>')
    s.append(f'<text x="24" y="30" font-size="17" font-weight="700">{esc(title)}</text>')
    s.append(f'<text x="24" y="49" font-size="11.5" class="muted">{esc(subtitle)}</text>')

    # legend: q colors on line 1, implementation line/marker on line 2
    ly = 70
    s.append('<text x="24" y="74" class="legend"><tspan font-weight="600">q</tspan> (color):</text>')
    lx = 122
    for q in ("50", "75", "90", "95", "100"):
        s.append(f'<line x1="{lx}" y1="70" x2="{lx+22}" y2="70" stroke="{Q_COL[q]}" stroke-width="2.5"/>')
        s.append(marker("circle", lx + 11, 70, 4.3, Q_COL[q], Q_COL[q]))
        s.append(f'<text x="{lx+28}" y="74" class="legend">q{q}</text>')
        lx += 76
    s.append('<text x="24" y="96" class="legend"><tspan font-weight="600">implementation</tspan> (line / marker):</text>')
    lx = 210
    for impl in ("rattle", "cpp"):
        st = IMPL_STYLE[impl]
        col = "#24292f"
        s.append(f'<line x1="{lx}" y1="92" x2="{lx+28}" y2="92" stroke="{col}" stroke-width="2"{st["dash"]}/>')
        s.append(marker(st["shape"], lx + 14, 92, 4.5, "#ffffff" if impl == "cpp" else col, col))
        s.append(f'<text x="{lx+36}" y="96" class="legend">{esc(impl_names[impl])}</text>')
        lx += 255

    # axes
    s.append(f'<rect x="{px0}" y="{py0}" width="{px1-px0}" height="{py1-py0}" fill="none" stroke="#d0d7de"/>')
    for t in yticks:
        yy = ypix(t)
        s.append(f'<line x1="{px0}" y1="{yy:.1f}" x2="{px1}" y2="{yy:.1f}" stroke="#eaeef2"/>')
        s.append(f'<text x="{px0-8}" y="{yy+3.5:.1f}" text-anchor="end" class="axis muted">{t:.0f}</text>')
    for mp in mps:
        xx = xpix(mp)
        s.append(f'<line x1="{xx:.1f}" y1="{py0}" x2="{xx:.1f}" y2="{py1}" stroke="#eaeef2"/>')
        s.append(f'<text x="{xx:.1f}" y="{py1+16}" text-anchor="middle" class="axis muted">{fmt_mp(mp)}</text>')
        s.append(f'<circle cx="{xx:.1f}" cy="{py1}" r="2" fill="#57606a"/>')
    s.append(f'<text x="{(px0+px1)/2:.1f}" y="{py1+38}" text-anchor="middle" class="axis">Image size (megapixels, log scale) — same photo downscaled</text>')
    s.append(f'<text x="24" y="{(py0+py1)/2:.1f}" transform="rotate(-90 24 {(py0+py1)/2:.1f})" text-anchor="middle" class="axis">Throughput (MP/s) — higher is better</text>')

    # lines and points; draw C++ first then Rattle so ours on top
    for impl in ("cpp", "rattle"):
        st = IMPL_STYLE[impl]
        for q in ("50", "75", "90", "95", "100"):
            pts = series.get((impl, q))
            if not pts:
                continue
            col = Q_COL[q]
            poly = " ".join(f"{xpix(p['mp']):.1f},{ypix(p['speed']):.1f}" for p in pts)
            s.append(f'<polyline points="{poly}" fill="none" stroke="{col}" stroke-width="2.1" opacity="0.9"{st["dash"]}/>')
            for p in pts:
                xx, yy, ybest = xpix(p["mp"]), ypix(p["speed"]), ypix(p["best"])
                s.append(f'<g><title>{esc(impl_names[impl])} {op} q{p["q"]} {esc(p["size"])} ({p["mp"]:.2f} MP): median {p["speed"]:.1f} MP/s ({p["med_ns"]:.3f} ns/px), best-round {p["best"]:.1f} MP/s ({p["min_ns"]:.3f} ns/px), {p["bytes"]} bytes</title>')
                s.append(f'<line x1="{xx:.1f}" y1="{yy:.1f}" x2="{xx:.1f}" y2="{ybest:.1f}" stroke="{col}" stroke-width="1.2" opacity="0.7"/>')
                s.append(f'<line x1="{xx-3.5:.1f}" y1="{ybest:.1f}" x2="{xx+3.5:.1f}" y2="{ybest:.1f}" stroke="{col}" stroke-width="1.2" opacity="0.7"/>')
                s.append(marker(st["shape"], xx, yy, 4.9, "#ffffff" if impl == "cpp" else col, col))
                s.append('</g>')
    # captions
    cy = H - 96
    for i, line in enumerate(caption_lines):
        s.append(f'<text x="24" y="{cy + i*16}" class="caption muted">{esc(line)}</text>')
    s.append('</svg>')
    path = os.path.join(OUT_DIR, out_name)
    open(path, "w").write("\n".join(s) + "\n")
    return path


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    uhdr = list(csv.DictReader(open(UHDR_CSV)))
    jpeg = list(csv.DictReader(open(JPEG_CSV)))
    outs = []

    uhdr_names = {"rattle": "ours Rattle UltraHDR", "cpp": "Google libultrahdr C++"}
    for op, oname in (("encode", "encode"), ("decode", "decode")):
        outs.append(draw_figure(
            uhdr, f"uhdr-{oname}-vs-cpp.svg", op,
            f"UltraHDR {oname} throughput vs image size and q — our Rattle vs Google libultrahdr (C++)",
            "Same downscaled gallery SDR/HDR pair · s=8 · q = base and gain-map quality · 4:2:0 · median throughput MP/s = 1000 / median ns/px",
            [
                "x = image size (MP, log scale); y = median throughput (MP/s = 1000 / median ns/px, higher is better). Marker = median; bar reaches best (min-time) round.",
                "Rounds: 15 for ≤2 MP, 7 for 4–8 MP, 5 for 15 MP, 3 for 30 MP; same-session interleaved on one pinned core.",
                "C++ baseline = Google libultrahdr v2.0.2, directional whole pipeline: C++ packs HDR as 10-bit HLG and uses default decode output while Rattle uses 8-bit RGBA, so streams differ beyond size/q.",
            ],
            uhdr_names,
        ))
    jpeg_names = {"rattle": "ours Rattle JPEG", "cpp": "libjpeg-turbo 2.1.5 C++ baseline"}
    for op, oname in (("encode", "encode"), ("decode", "decode")):
        outs.append(draw_figure(
            jpeg, f"jpeg-{oname}-vs-libjpeg-turbo.svg", op,
            f"Plain JPEG {oname} throughput vs image size and q — our Rattle vs libjpeg-turbo 2.1.5 C++ baseline",
            "Same downscaled gallery photo · 4:2:0 · RGBA8888 in / RGBA8888 out · median throughput MP/s = 1000 / median ns/px",
            [
                "x = image size (MP, log scale); y = median throughput (MP/s = 1000 / median ns/px, higher is better). Marker = median; bar reaches best (min-time) round.",
                "Rounds: 15 for ≤2 MP, 7 for 4–8 MP, 5 for 15 MP, 3 for 30 MP; same-session interleaved on one pinned core.",
                "C++ baseline = libjpeg-turbo 2.1.5 plain-JPEG C API (JDCT_ISLOW, 4:2:0, fancy upsampling) on identical bytes/size/q; internal conversion/upsampling differs, so directional.",
            ],
            jpeg_names,
        ))
    for p in outs:
        print(p)


if __name__ == "__main__":
    main()
