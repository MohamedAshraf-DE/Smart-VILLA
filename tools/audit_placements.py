"""Phase 6 placement audit: list models whose base rests on nothing (floating) or sinks into
the surface below. Reads export/villa_layout.json (written by the app at start-up).

A model is supported when the bottom of its bounds lies within TOL of the top of a static
box (walls, shelves, counters, floors), a walk surface, the terrain, or another model's
bounds, at the model's footprint centre or at most of 5 footprint points (centre + the
corners pulled 30 % inwards). Bounds are boxes, so a round table top counts over its
corners: the visual check of the flagged items (and of the round tables) is still needed.
Usage: py -3.12 -I tools/audit_placements.py [layout.json]"""
import json, sys, collections
L = json.load(open(sys.argv[1] if len(sys.argv) > 1 else "export/villa_layout.json"))
TOL = 0.025
SKIP = {"tv", "lighting", "art", "tree", "grass", "rock", "hedge", "flower", "shrub", "palm", "ground", "car", "vegetation", "coast"}
boxes = [(b[0], b[1]) for b in L["static_boxes"]] + [(w[0], w[1]) for w in L["walk_surfaces"]]
models = L["models"]
cats = collections.Counter(m["category"] for m in models)
print("categories:", dict(cats))
t = L["terrain"]
def terrain(x, z):
    i = min(max(int(round(x - t["x0"])), 0), t["n"] - 1); j = min(max(int(round(z - t["z0"])), 0), t["n"] - 1)
    return t["heights"][j * t["n"] + i]
def tops_at(x, z, me):
    out = []
    for lo, hi in boxes:
        if lo[0] - 0.01 <= x <= hi[0] + 0.01 and lo[2] - 0.01 <= z <= hi[2] + 0.01: out.append(hi[1])
    for o in models:
        if o is me: continue
        lo, hi = o["bounds_min"], o["bounds_max"]
        if lo[0] <= x <= hi[0] and lo[2] <= z <= hi[2]: out.append(hi[1])
    out.append(terrain(x, z))
    return out
bad = []
for m in models:
    if m["category"] not in ("decor", "furniture", "plant"): continue
    lo, hi = m["bounds_min"], m["bounds_max"]
    if not (-38 < lo[0] < 38 and -38 < lo[2] < 38): continue      # the exported terrain grid covers +-40 m
    if m["category"] == "plant" and lo[1] < 0.2 and "pot" not in m["file"] and "planter" not in m["file"]: continue   # planted in the ground
    if hi[1] - lo[1] > 3.5: continue
    cx, cz = (lo[0] + hi[0]) / 2, (lo[2] + hi[2]) / 2
    pts = [(cx, cz)] + [(cx + (x - cx) * 0.7, cz + (z - cz) * 0.7) for x in (lo[0], hi[0]) for z in (lo[2], hi[2])]
    ok, gaps = 0, []
    for x, z in pts:
        below = [y for y in tops_at(x, z, m) if y <= lo[1] + 0.06]
        g = lo[1] - max(below) if below else 9.0
        gaps.append(g); ok += abs(g) <= TOL
    if ok < 3:
        bad.append((min(gaps, key=abs), m))
for g, m in sorted(bad, key=lambda b: -abs(b[0])):
    print(f"{'FLOATS' if g > 0 else 'SINKS '} {g:+.3f} m  {m['category']:10s} {m['file']:55s} at {[round(v, 3) for v in m['position']]}")
print(len(bad), "flagged of", len(models))
