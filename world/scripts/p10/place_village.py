"""Where the houses, road signs, fences and lanterns stand (Phase 10): py -3.12 -I world/scripts/p10/place_village.py
Reads world/export/centerline.json, writes world/export/village.txt (read by MountainWorld.cpp and compose_forest.py):
model x y z yaw scale  half-size of the solid box x y z (0 = none)  radius kept free of plants; y = -999: set on the terrain."""
import json, math, os
import numpy as np
ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..")); EX = os.path.join(ROOT, "world", "export")
C = json.load(open(os.path.join(EX, "centerline.json"))); S = C["samples"]; n = len(S); J = C["joint"]
P = np.array([s["p"] for s in S]); T = np.array([s["t"] for s in S]); DI, WA = np.array([s["ditch"] for s in S]), np.array([s["wall"] for s in S]) > 0
open_ = np.array([s["bridge"] or s["shed"] or s["sea"] for s in S]); sea = np.nonzero([s["sea"] for s in S])[0]; W = C["half_width"]
turn = np.r_[0, T[:-1, 0] * T[1:, 1] - T[:-1, 1] * T[1:, 0]]; turn = np.convolve(turn, np.ones(9) / 9, "same")         # > 0: to the right (x east, z south)
busy = lambda i: 340 <= i <= 480                                    # the town sign and the view to it
L = []; yaw = lambda fx, fz: math.degrees(math.atan2(fx, fz))


def put(m, x, z, a, y=-999.0, s=1.0, box=(0, 0, 0), keep=0.0): L.append("%s %.2f %.2f %.2f %.1f %.2f %.2f %.2f %.2f %.2f" % (m, x, y, z, a, s, *box, keep))


def beside(i, sg, lat): return P[i, 0] + sg * T[i, 1] * lat, P[i, 2] - sg * T[i, 0] * lat


def sign(m, i, sg, inward=.12, back=False, lat=None):
    """On side sg (+1 left) of station i, facing oncoming drivers (back: those coming down)"""
    k = 0 if sg > 0 else 1
    if busy(i) or open_[i] or (WA[i, k] and DI[i, k]): return False
    lat = lat or (W + .46 if DI[i, k] or WA[i, k] else W + .95); x, z = beside(i, sg, lat); d = -1 if not back else 1
    f = d * T[i] - inward * sg * np.array([T[i, 1], -T[i, 0]]); put(m, x, z, yaw(*f), keep=.35); return True


def near(m, i, sg, **kw):
    for o in range(0, 25):
        for q in (sg, -sg) if o > 12 else (sg,):
            if sign(m, i - o, q, **kw): return i - o
    return None


R = 1 / np.maximum(np.abs(turn), 1e-6); bend = (R < 60) & (np.arange(n) > 60); k = 0; nb = 0
while k < n:
    if not bend[k]: k += 1; continue
    e = k
    while e + 1 < n and (bend[e + 1] or bend[min(n - 1, e + 12)]): e += 1
    s = np.sign(turn[k:e + 1].sum()); right = s > 0; tight = R[k:e + 1].min() < 34; out = 1 if right else -1                     # outside of the bend
    if e - k > 14 and not busy(k) and not busy(e):
        nb += 1; near("sign_right" if right else "sign_left", max(20, k - 42), 1)
        if tight:
            for i in range(k + 4, e - 2, 8): sign("sign_chevron_right" if right else "sign_chevron_left", i, out, .35)
            near("curve_mirror", (k + e) // 2 + 4, out, inward=.75)
        near("sign_left" if not right else "sign_right", min(n - 1, e + 46), -1, back=True)
    k = e + 1
for m, i, sg in (("sign_40", 96, 1), ("sign_animals", 560, 1), ("sign_slippery", 1180, 1), ("sign_40", 1440, 1), ("sign_animals", 2060, 1), ("sign_slippery", 2900, 1), ("sign_40", 3600, 1), ("sign_animals", 5230, -1), ("sign_40", 5160, 1)): near(m, i, sg)
near("sign_place", sea[0] - 46, 1, lat=W + 2.3)
for i, back in ((sea[0] - 4, False), (sea[-1] + 4, True)):           # a stone with the bridge's name at each end
    for sg in (1, -1): x, z = beside(i, sg, W + 1.15); f = (1 if back else -1) * T[i]; put("sign_bridge", x, z, yaw(*f), y=P[i, 1] - .12, box=(.3, 1.7, .3), keep=.6)
for h in C["houses"]:
    i = int(h["s"]); a = yaw(h["fx"], h["fz"]); dims = dict(house_a=(5.1, 5.2, 4.1), house_b=(4.7, 7.4, 4.2), house_c=(4.3, 5.4, 3.5))[h["model"]]; f = np.array([h["fx"], h["fz"]]); r = np.array([f[1], -f[0]]); c = np.array([h["x"], h["z"]])
    put(h["model"], *c, a, y=h["y"], box=dims, keep=dims[0] + 1.6); hl, hw = h["hl"] - 1.0, h["hw"]
    for sx in (-1, 1):                                                # fences down the sides of the yard and a little way along the front
        for j in range(int((2 * hw - 2) / 1.82)): q = c + r * sx * hl + f * (hw - 1.9 - 1.82 * j); put("fence", *q, a + 90 * sx, box=(.95, 1.2, .08), keep=.5)
        for j in range(2): q = c + r * sx * (hl - .95 - 1.82 * j) + f * (hw - .95); put("fence", *q, a, box=(.95, 1.2, .08), keep=.5)
    for sx in (-1, 1): q = c + r * sx * (hl - 5.2) + f * (hw - 1.2); put("stone_lantern", *q, a, box=(.3, 1.8, .3), keep=.7)
open(os.path.join(EX, "village.txt"), "w", newline="\n").write("\n".join(L) + "\n")
from collections import Counter
print(nb, "bends;", dict(Counter(l.split()[0] for l in L)))
