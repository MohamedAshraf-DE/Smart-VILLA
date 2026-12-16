"""PCG points -> planted forest (Phase 9): py -3.12 world/unreal/compose_forest.py

Unreal's PCG graph (pcg_forest.py) decides WHERE things grow: clusters, clearings, slope, distance to the
road, moisture. This script decides WHAT grows there and writes world/export/forest.json for the OpenGL
engine: species by ecology (stands of firs, pines and cedars that change over ~90 m, maples where there is
light, ferns in damp ground), size, and a stable id (the order of the points, which is deterministic).
"""
import json, os
import numpy as np
ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")); EX = os.path.join(ROOT, "world", "export"); MD = os.path.join(ROOT, "assets", "models", "p9")
REP = json.load(open(os.path.join(MD, "report.json"))); PL = json.load(open(os.path.join(MD, "plants.json"))); OLD = json.load(open(os.path.join(EX, "forest_p84.json")))
F = ["species", "trunk_radius", "footprint", "embed", "tilt"]; SP = {}        # name -> (trunk radius, footprint, embed, tilt, kind line)


def old(n, trunk=None):
    i = OLD["species"].index(n); SP[n] = [OLD[k][i] for k in F[1:]] + ["-"]


def tree(n, branch, twig, tint, bb, near=15, mid=40, far=88):
    r = REP[n]; SP[n] = [r["trunk"], max(0.3, r["trunk"] * 1.3), 0.14, 0.0, "p9 tree %.2f %g %g %g %g wind %.3f 0 %g %g 1 1 tint %g %g %g bb %g %g %g" % (r["height"], 0, near, mid, far, r["height"] * 0.016, branch, twig, *tint, *bb)]


def plant(n, bands, lean, flutter, tint=(1, 1, 1), wake=1.0):
    r = PL[n]; SP[n] = [0.0, min(0.45, r["radius"] * 0.6), 0.03, 0.88, "p9 plant %.2f %g %g %g %g wind 0 0 %g %g 2 %g tint %g %g %g bb 1 1 1" % (r["height"], *bands, lean, flutter, wake, *tint)]


for v in "abc":
    tree("fir_tree_" + v, 0.030, 0.045, (0.62, 0.70, 0.55), (0.43, 0.48, 0.36))
    tree("pine_tree_" + v, 0.026, 0.040, (0.70, 0.80, 0.58), (0.50, 0.57, 0.41))
    tree("fir_sapling_" + v, 0.045, 0.060, (0.66, 0.76, 0.56), (0.46, 0.52, 0.38), 12, 30, 70)
    tree("pine_sapling_" + v, 0.038, 0.050, (0.76, 0.90, 0.64), (0.52, 0.60, 0.42), 12, 30, 70)
G = (0, 5, 12, 30)
for n in ("grass_low", "grass_tuft", "grass_wild", "celandine", "periwinkle", "herb"): plant(n, G, 0.30, 0.004, (0.56, 0.60, 0.44) if "grass" in n else (0.85, 0.9, 0.75))
for n in ("meadow_a", "meadow_b"): plant(n, (0, 6, 14, 40), 0.34, 0.004, (0.40, 0.43, 0.27))
for n in ("fern_big", "fern_mid", "fern_group"): plant(n, (0, 6, 14, 36), 0.15, 0.005, (0.48, 0.60, 0.44))
for n in ("fern_royal", "fern_stand"): plant(n, (0, 7, 16, 42), 0.13, 0.004, (0.34, 0.47, 0.34))
for n in ("shrub_dense_a", "shrub_dense_b", "bush_a", "bush_b", "bush_c", "bush_d"): plant(n, (0, 8, 20, 52), 0.10, 0.006, (0.75, 0.8, 0.65), 0.8)
for n in OLD["species"]: old(n)
names = list(SP); ix = {n: i for i, n in enumerate(names)}


def noise(x, z, size, seed):
    """Smooth value noise 0..1"""
    fx, fz = x / size, z / size; i, j = np.floor(fx).astype(int), np.floor(fz).astype(int); u, v = fx - i, fz - j; u, v = u * u * (3 - 2 * u), v * v * (3 - 2 * v)
    h = lambda a, b: np.modf(np.abs(np.sin(a * 127.1 + b * 311.7 + seed * 74.7) * 43758.5453))[0]
    return (h(i, j) * (1 - u) + h(i + 1, j) * u) * (1 - v) + (h(i, j + 1) * (1 - u) + h(i + 1, j + 1) * u) * v


def choose(P, table, rng):
    """table: [(species, weight array or number, smallest, largest scale)] -> species index, scale"""
    n = len(P); W = np.array([np.broadcast_to(np.maximum(w, 0), n) for _, w, _, _ in table], float).T; W = np.cumsum(W, 1); r = rng.random(n) * W[:, -1]; k = (r[:, None] >= W).sum(1).clip(0, len(table) - 1)
    lo, hi = np.array([t[2] for t in table])[k], np.array([t[3] for t in table])[k]; s = np.array([ix[t[0]] for t in table])[k]
    return s, lo + (hi - lo) * rng.beta(1.7, 2.2, n)


# the old town sign (MountainWorld.cpp placeSign): its spot and the view to it from the bend stay open
CL = json.load(open(os.path.join(EX, "centerline.json")))["samples"]; ST = 454
sp, st = np.array(CL[ST]["p"])[[0, 2]], np.array(CL[ST]["t"]); SIGN = sp + np.array([-st[1], st[0]]) * 7.4
EYES = [np.array(CL[i]["p"])[[0, 2]] + np.array([CL[i]["t"][1], -CL[i]["t"][0]]) * lat for i in range(ST - 95, ST - 4, 3) for lat in (1.8, -1.0)]


def near_sign(x, z, circle, corridor):
    P = np.c_[x, z]; d = np.full(len(P), 1e9); bad = np.linalg.norm(P - SIGN, axis=1) < circle
    for e in EYES:
        ab = SIGN - e; t = np.clip(((P - e) @ ab) / (ab @ ab), 0, 1); d = np.minimum(d, np.linalg.norm(P - e - t[:, None] * ab, axis=1))
    return bad | (d < corridor)


out, count = [], {}
for li, layer in enumerate(("canopy", "edge", "shrub", "fern", "floor", "verge", "rock", "debris")):
    P = np.fromfile(os.path.join(EX, "pcg", layer + ".f32"), np.float32).reshape(-1, 8).astype(float); rng = np.random.default_rng(900 + li); P = P[P[:, 5] > 4.95]   # nothing on the concrete apron behind the ditch
    keep_off = {"canopy": (5.5, 3.4), "edge": (4.5, 2.8), "shrub": (2.9, 2.0), "rock": (2.6, 1.6), "debris": (3.0, 1.6), "fern": (1.0, 1.0)}.get(layer)
    if keep_off: P = P[~near_sign(P[:, 0], P[:, 1], *keep_off)]
    x, z, road, slope, wet = P[:, 0], P[:, 1], P[:, 5], P[:, 6], P[:, 7]
    a, b, c = noise(x, z, 90, 1), noise(x, z, 70, 2), noise(x, z, 34, 3); ss = lambda e0, e1, v: (lambda t: t * t * (3 - 2 * t))(np.clip((v - e0) / (e1 - e0), 0, 1))
    cedar, pine, light = ss(.52, .68, a), ss(.55, .72, b) * (1 - ss(.52, .68, a)), 1 - ss(9, 26, road)
    if layer == "canopy":
        fir = (1 - .6 * cedar) * (1 - pine) + 0.15
        T = [("fir_tree_a", fir * 1.2, 0.95, 1.42), ("fir_tree_b", fir * .9, 0.95, 1.5), ("fir_tree_c", fir * .55, 0.9, 1.35), ("pine_tree_a", pine, .85, 1.25), ("pine_tree_b", pine * .8, .9, 1.3), ("pine_tree_c", pine * .9, .85, 1.25),
             ("sugi_a", cedar * .4, .8, 1.12), ("sugi_b", cedar * .4, .78, 1.08), ("sugi_c", cedar * .35, .8, 1.12), ("maple_orange", light * .22 * ss(.4, .8, c), .9, 1.25), ("maple_red", light * .20 * ss(.5, .85, c), .85, 1.2), ("maple_yellow", light * .22 * ss(.3, .7, 1 - c), .9, 1.25)]
    elif layer == "edge":
        T = [("maple_red", .7, .7, 1.05), ("maple_orange", .9, .7, 1.1), ("maple_orange2", .7, .7, 1.1), ("maple_yellow", .9, .7, 1.1), ("fir_sapling_a", .7, .55, 1.0), ("fir_sapling_b", .7, .55, 1.05), ("pine_sapling_b", .35 + pine, .5, .9), ("pine_sapling_c", .35 + pine, .6, 1.0), ("fir_tree_b", .5, .7, .95)]
    elif layer == "shrub":
        T = [("shrub_dense_a", .9, .9, 1.9), ("shrub_dense_b", .9, .9, 1.9), ("fern_royal", .9 + wet, .9, 1.6), ("bush_a", .35, .7, 1.2), ("bush_b", .4, .8, 1.3), ("bush_c", .3, .7, 1.2), ("bush_d", .4, .8, 1.3), ("fir_sapling_c", .20, .28, .7), ("fir_sapling_b", .20, .25, .6), ("pine_sapling_c", .10 + .2 * pine, .25, .6), ("shrub_a", .4, .9, 1.5), ("shrub_b", .4, .9, 1.5)]
    elif layer == "fern":
        T = [("fern_royal", 1.5 + wet, .7, 1.45), ("fern_stand", 1.5 + wet, .9, 1.6), ("fern_big", .35, .7, 1.15), ("fern_mid", .4, .8, 1.3), ("fern_group", .5, .9, 1.5), ("nettle", .3, 1., 2.)]
    elif layer == "floor":
        T = [("celandine", .5 * c + .1, .8, 1.3), ("grass_low", 1.0 * (1 - c) + .3, .9, 1.5), ("herb", .35, .9, 1.4), ("fern_stand", .7, .55, 1.0), ("weed", .3, 1., 1.8), ("fern_group", .35, .6, 1.1), ("grass_tuft", .5, .9, 1.4)]
    elif layer == "verge":
        near = 1 - ss(5.5, 8.5, road)
        T = [("grass_wild", .9, .8, 1.4), ("grass_tuft", .9, .8, 1.4), ("grass_low", .8 + near, .7, 1.2), ("meadow_a", .5 * (1 - near) + .12, .6, 1.15), ("meadow_b", .5 * (1 - near) + .12, .6, 1.15), ("celandine", .25, .7, 1.1), ("herb", .2, .8, 1.3), ("fern_royal", .45 * (1 - near), .6, 1.1), ("fern_stand", .5, .5, .95)]
    elif layer == "rock": T = [("rock_%02d" % i, 1.0, .5, 1.5) for i in range(1, 14)]
    else: T = [("deadwood", .5, .7, 1.4), ("stump", .9, .7, 1.4), ("roots", .25, .7, 1.1)]
    s, sc = choose(P, T, rng)
    for i in range(len(P)): out.append("%d,%.2f,0,%.2f,%.0f,%.3f" % (s[i], x[i], z[i], P[i, 2] % 360, sc[i]))
    for k, n in zip(*np.unique(s, return_counts=True)): count[names[k]] = count.get(names[k], 0) + int(n)
rng = np.random.default_rng(454)                                   # grass and ferns grown up around its posts
face = np.array(CL[ST - 34]["p"])[[0, 2]] - SIGN; face /= np.linalg.norm(face); right = np.array([face[1], -face[0]])
for n, cnt, smin, smax in (("grass_tuft", 26, .8, 1.5), ("grass_wild", 18, .7, 1.2), ("fern_stand", 9, .7, 1.2), ("fern_royal", 7, .7, 1.15), ("grass_low", 16, .9, 1.4), ("herb", 8, .8, 1.3)):
    for _ in range(cnt):
        post = rng.choice([-1.15, 1.15, 0.0], p=[.4, .4, .2]); u, v = post + rng.normal(0, .55), rng.normal(0, .45) + (0.1 if rng.random() < .5 else -0.35)
        q = SIGN + right * u + face * v; out.append("%d,%.2f,0,%.2f,%.0f,%.3f" % (ix[n], q[0], q[1], rng.random() * 360, smin + (smax - smin) * rng.random()))
with open(os.path.join(EX, "forest.json"), "w", newline="\n") as f:
    f.write('{"format": "instances: flat [species index, x, y, z, yaw degrees, scale] (OpenGL axes, metres; y is set on the rendered terrain)",\n"species": %s,\n' % json.dumps(names))
    for k, key in enumerate(F[1:]): f.write('"%s": %s,\n' % (key, json.dumps([round(SP[n][k], 3) for n in names])))
    f.write('"kinds": %s,\n"instances": [%s]}\n' % (json.dumps([SP[n][4] for n in names]), ",\n".join(out)))
print(len(out), "instances"); print(count)
