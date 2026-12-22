#!/usr/bin/env python3
"""Generate the downscaled same-image inputs for the size × q figures.

Source: the existing 30 MP gallery photo (4472×6708, 2:3).  Each target size
is a 2:3 bilinear/Lanczos downscale of that same source, so our Rattle codec,
Google libultrahdr C++, and the libjpeg-turbo baseline all consume exactly the
same RGBA bytes.  For the UltraHDR pair, HDR is a deterministic brighter
version of SDR: hdr = min(255, (sdr*3 + 17)//2) on each RGB channel.

Usage: gen_sizes.py [--source PATH] [--outdir DIR] [--csv NOTES_CSV]
Writes {outdir}/{w}x{h}_sdr.rgba and {w}x{h}_hdr.rgba.
"""
import argparse
import csv
import os
import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEFAULT_SRC = "/home/mgt/.hermes/cache/scratch/benchfinal/gallery-primary.jpg"
DEFAULT_OUT = "/home/mgt/.hermes/cache/scratch/benchmatrix_b3626a0/sizes_fix"
DEFAULT_CSV = os.path.join(ROOT, "notes", "benchmatrix-sizes.csv")

# (W, H) all 2:3 and multiples of 8 except the exact 30 MP source dimensions.
SIZES = [
    (448, 672),     # ~0.30 MP
    (816, 1224),    # ~1.00 MP
    (1152, 1728),   # ~1.99 MP
    (1632, 2448),   # ~4.00 MP
    (2304, 3456),   # ~7.96 MP
    (3168, 4752),   # ~15.05 MP
    (4472, 6708),   # ~30.00 MP (original)
]

ap = argparse.ArgumentParser()
ap.add_argument("--source", default=DEFAULT_SRC)
ap.add_argument("--outdir", default=DEFAULT_OUT)
ap.add_argument("--csv", default=DEFAULT_CSV)
args = ap.parse_args()
os.makedirs(args.outdir, exist_ok=True)
src = Image.open(args.source).convert("RGB")
rows = []
for w, h in SIZES:
    if src.size == (w, h):
        rgb = np.asarray(src, dtype=np.uint8)
    else:
        rgb = np.asarray(src.resize((w, h), Image.Resampling.LANCZOS), dtype=np.uint8)
    sdr = np.empty((h, w, 4), dtype=np.uint8)
    sdr[:, :, :3] = rgb
    sdr[:, :, 3] = 255
    hdr_rgb = np.minimum(255, (rgb.astype(np.uint16) * 3 + 17) // 2).astype(np.uint8)
    hdr = np.empty((h, w, 4), dtype=np.uint8)
    hdr[:, :, :3] = hdr_rgb
    hdr[:, :, 3] = 255
    tag = f"{w}x{h}"
    sdr.tofile(os.path.join(args.outdir, f"{tag}_sdr.rgba"))
    hdr.tofile(os.path.join(args.outdir, f"{tag}_hdr.rgba"))
    mp = (w * h) / 1e6
    rows.append({"size": tag, "width": w, "height": h, "megapixels": f"{mp:.4f}"})
    print(f"{tag} {w}x{h} {mp:.4f} MP")
if args.csv:
    os.makedirs(os.path.dirname(os.path.abspath(args.csv)), exist_ok=True)
    with open(args.csv, "w", newline="") as f:
        wr = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        wr.writeheader()
        wr.writerows(rows)
    print("wrote", args.csv)
