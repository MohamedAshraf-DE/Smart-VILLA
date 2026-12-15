"""Compare two fixed-step 1080p --record DIR --mountain runs (NumPy and Pillow).

Run python tools/measure_taa.py BEFORE AFTER on the JPEG sequences, before
encoding. Use --no-taa for BEFORE. These are image-space proxies, so also
inspect the clips for blur, shadows and disocclusion around moving edges.
"""
import argparse
from pathlib import Path

import numpy as np
from PIL import Image


def read(folder, index):
    with Image.open(folder / f"f{index:05d}.jpg") as frame:
        if frame.size != (1920, 1080):
            raise ValueError("Use --offscreen --width 1920 --height 1080")
        return np.asarray(frame.convert("L"), dtype=np.int16)


def canopy(frame, dx=0, dy=0):
    # Twelve 48x48 tiles above the gate. Later frames also include poles.
    area = frame[210+dy:306+dy, 816+dx:1104+dx]
    return area.reshape(2, 48, 6, 48).transpose(0, 2, 1, 3).reshape(12, 48, 48)


def compare(current, previous):
    # Match on the baseline only. Use identical offsets for both clips, and
    # integer samples so the measurement cannot blur one of the sequences.
    target = canopy(current[0])[:, ::3, ::3]
    offsets = [(x, y) for y in range(-4, 5) for x in range(-4, 5)]
    errors = [np.abs(target - canopy(previous[0], x, y)[:, ::3, ::3]).mean((1, 2))
              for x, y in offsets]
    best = np.argmin(errors, axis=0)
    for now, old in zip(current, previous):
        aligned = np.stack([canopy(old, *offsets[k])[j] for j, k in enumerate(best)])
        raw = np.abs(canopy(now) - canopy(old))
        delta = np.abs(canopy(now) - aligned)
        yield raw.mean(), (raw > 20).mean() * 100, delta.mean(), (delta > 20).mean() * 100


def edge_contrast(crop):
    dx = np.abs(crop[1:-1, 2:] - crop[1:-1, :-2])
    dy = np.abs(crop[2:, 1:-1] - crop[:-2, 1:-1])
    edges = np.maximum(dx, dy).ravel()
    n = edges.size // 100
    return np.partition(edges, -n)[-n:].mean()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    args = parser.parse_args()
    flicker, detail = [], []
    for i in range(330):
        pair = [read(folder, i) for folder in (args.before, args.after)]
        if i:
            flicker.append(list(compare(pair, previous)))
        if 90 <= i < 310 and i % 4 == 0:
            detail.append([(edge_contrast(f[511:756, 799:1121]),
                            edge_contrast(f[785:1050, 440:1500])) for f in pair])
        previous = pair
    print("                        Before      After")
    labels = ["Raw MAE", "Raw >20 (%)", "Aligned MAE", "Aligned >20 (%)",
              "Car edge contrast", "Road edge contrast"]
    values = np.hstack((np.mean(flicker, axis=0), np.mean(detail, axis=0)))
    for label, (before, after) in zip(labels, values.T):
        print(f"{label:20} {before:9.3f}  {after:9.3f}")


if __name__ == "__main__":
    main()
