"""PCG points -> planted forest (Phase 9): py -3.12 world/unreal/compose_forest.py

Unreal's PCG graph (pcg_forest.py) decides WHERE things grow: clusters, clearings, slope, distance to the
road, moisture. This script decides WHAT grows there and writes world/export/forest.json for the OpenGL
engine (Phase 10: the road beyond the old summit and the thick verges are planted here, see beyond() and
verges(), with the densities Unreal's graph gave the rest): species by ecology (stands of firs, pines and cedars that change over ~90 m, maples where there is
light, ferns in damp ground), size, and a stable id (the order of the points, which is deterministic).
"""
import json, os, sys
import numpy as np
from PIL import Image
from scipy import spatial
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


# ---- Phase 10
SA = {k: np.array([s[k] for s in CL]) for k in ("p", "t", "ditch", "wall", "bridge", "shed", "sea")}; META = json.load(open(os.path.join(EX, "centerline.json"))); JN = META["joint"]
VIL = [l.split() for l in open(os.path.join(EX, "village.txt"))]; VX = np.array([[float(l[1]), float(l[3]), float(l[9])] for l in VIL]); KD = spatial.cKDTree(SA["p"][:, [0, 2]])
MS = json.load(open(os.path.join(EX, "pcg", "site.json"))); M1, M2 = (np.asarray(Image.open(os.path.join(EX, "pcg", f))).astype(np.float32) / 255 for f in ("site.png", "site2.png"))


def mask(m, x, z): return m[np.clip((z - MS["z0"]).astype(int), 0, m.shape[0] - 1), np.clip((x - MS["x0"]).astype(int), 0, m.shape[1] - 1)]
def keep_village(x, z, extra=0.0): d = np.hypot(x[:, None] - VX[None, :, 0], z[:, None] - VX[None, :, 1]) - VX[None, :, 2]; return d.min(1) > extra


def points(x, z, rng):
    """PCG layout: x, z, yaw, scale, id, distance to the road, slope, moisture"""
    m = mask(M1, x, z); d, k = KD.query(np.c_[x, z]); return np.c_[x, z, rng.random(len(x)) * 360, np.ones(len(x)), np.arange(len(x)), d, m[:, 1] * 2, m[:, 2]], k


def beyond(layer, P, rng):
    """The layer's density by distance from the road, measured on the old section, carried on past the old summit"""
    k = KD.query(P[:, :2])[1]; P = P[(k < JN - 30) & keep_village(P[:, 0], P[:, 1], .3)]
    g = np.mgrid[0:M1.shape[0], 0:M1.shape[1]].reshape(2, -1); gx, gz = g[1] + MS["x0"] + .5, g[0] + MS["z0"] + .5; ok = mask(M1, gx, gz)[:, 3] > .5; gx, gz = gx[ok], gz[ok]; d, kg = KD.query(np.c_[gx, gz], distance_upper_bound=135); ok = np.isfinite(d); gx, gz, d, kg = gx[ok], gz[ok], d[ok], kg[ok]
    e = np.array([0, 5.3, 6, 7, 8.5, 10, 12, 15, 20, 27, 36, 50, 70, 95, 135]); old_, new_ = kg < JN - 30, kg >= JN - 30; a = np.histogram(d[old_], e)[0]; r = np.histogram(P[:, 5], e)[0] / np.maximum(a, 60)
    gx, gz, d = gx[new_], gz[new_], d[new_]; w = r[np.digitize(d, e).clip(1, len(e) - 1) - 1] * (.35 + 1.3 * noise(gx, gz, 17, 5 + len(layer)))
    if layer in ("canopy", "edge"): w = w * (mask(M2, gx, gz)[:, 0] > .5)
    if layer == "canopy": w = np.where(d < 13, w * .25, w * 1.1)        # by the road: maples instead (below)
    c = rng.poisson(w); x, z = np.repeat(gx, c) + rng.random(c.sum()) - .5, np.repeat(gz, c) + rng.random(c.sum()) - .5
    if layer in ("canopy", "edge"):                                     # no two trunks closer than 2.6 m
        t = spatial.cKDTree(np.c_[x, z]); keep = np.ones(len(x), bool)
        for i, j in sorted(t.query_pairs(2.6)): keep[j] &= not keep[i]
        x, z = x[keep], z[keep]
    N = points(x, z, rng)[0]; N = N[keep_village(N[:, 0], N[:, 1], 1.2 if layer in ("canopy", "edge") else .1)]; return np.r_[P, N]


def along(step, lat0, lat1, rng, s0=14, s1=None):
    """Random spots beside the road on both sides: x, z, station, side, lateral"""
    s1 = s1 or len(CL) - 4; m = int((s1 - s0) / step); R_ = []
    for sg in (1, -1):
        s = s0 + (np.arange(m) + rng.random(m)) * step; i = s.astype(int).clip(0, len(CL) - 1); la = lat0 + (lat1 - lat0) * rng.random(m); f = s - i; p, t = SA["p"][i], SA["t"][i]
        R_.append(np.c_[p[:, 0] + t[:, 0] * f + sg * t[:, 1] * la, p[:, 2] + t[:, 1] * f - sg * t[:, 0] * la, i, np.full(m, 0 if sg > 0 else 1), la])
    Q = np.concatenate(R_); i, sd = Q[:, 2].astype(int), Q[:, 3].astype(int); blk = SA["bridge"][i] | SA["shed"][i] | SA["sea"][i]
    d, k = KD.query(Q[:, :2]); ok = ~blk & (d > lat0 - .06)             # (on a hairpin's inside another station may be nearer)
    lb = META["layby"]; a = (Q[:, 0] - lb["cx"]) * lb["ux"] + (Q[:, 1] - lb["cz"]) * lb["uz"]; b = -(Q[:, 0] - lb["cx"]) * lb["uz"] + (Q[:, 1] - lb["cz"]) * lb["ux"]; ok &= ~((np.abs(a) < lb["half_length"] + .6) & (np.abs(b) < lb["half_width"] + .5))
    pz = META["plaza"]; a = (Q[:, 0] - pz["cx"]) * pz["ux"] + (Q[:, 1] - pz["cz"]) * pz["uz"]; b = -(Q[:, 0] - pz["cx"]) * pz["uz"] + (Q[:, 1] - pz["cz"]) * pz["ux"]; ok &= ~((np.abs(a) < pz["length"] / 2 + .6) & (np.abs(b) < pz["half_width"] + .6))
    for h in META["houses"]: ok &= ~((np.abs(i - int(h["s"])) < 5) & (sd == (0 if h["side"] > 0 else 1)))         # the way into the yard
    return Q[ok], i[ok], sd[ok]


def verges():
    """Grass and weeds right up to the asphalt on both sides of the whole road, thicker in patches; bushes and maples behind"""
    rng = np.random.default_rng(1010); add = []
    def emit(Q, T):
        s, sc = choose(Q, T, rng)
        for q, a, b in zip(Q, s, sc): add.append("%d,%.2f,0,%.2f,%.0f,%.3f" % (a, q[0], q[1], rng.random() * 360, b)); count[names[a]] = count.get(names[a], 0) + 1
    for lat0, lat1, step, low in ((3.64, 4.14, .20, True), (4.10, 4.95, .27, False), (4.95, 6.3, .22, False)):
        Q, i, sd = along(step, lat0, lat1, rng); ditch, wall = SA["ditch"][i, sd], SA["wall"][i, sd] > 0; la = Q[:, 4]
        ok = ~(ditch & (la > 4.16) & (la < 4.98)) & ~(wall & (la > 4.45)); c = noise(Q[:, 0], Q[:, 1], 9, 21); ok &= rng.random(len(Q)) < np.where(ditch | wall, .75, .50) + .75 * c
        Q, ditch, wall, c = Q[ok], ditch[ok], wall[ok], c[ok]; calm = (ditch | wall).astype(float)
        if low: emit(Q, [("grass_low", 1.0, .75, 1.25), ("grass_tuft", .85, .65, 1.1), ("weed", .35, .7, 1.3), ("grass_wild", .25 * (1 - calm), .5, .8), ("herb", .22, .6, 1.0), ("celandine", .12, .6, .9)])
        else: emit(Q, [("grass_wild", .9, .75, 1.3), ("grass_tuft", .9, .8, 1.45), ("meadow_a", .55 * c, .55, 1.0), ("meadow_b", .55 * c, .55, 1.0), ("grass_low", .6, .9, 1.4), ("weed", .30, .9, 1.7), ("nettle", .10, .8, 1.5), ("fern_stand", .28 * (1 - c), .55, .95), ("herb", .15, .8, 1.3)])
    tr = np.array([[float(v) for v in l.split(",")[:5]] for l in out if names[int(l.split(",")[0])].startswith(TREES)]); trunks = spatial.cKDTree(tr[:, [1, 3]])
    Q, i, sd = along(3.1, 5.9, 8.8, rng); ok = (mask(M1, Q[:, 0], Q[:, 1])[:, 3] > .5) & ~near_sign(Q[:, 0], Q[:, 1], 3.0, 2.0) & keep_village(Q[:, 0], Q[:, 1], .6) & ~((SA["wall"][i, sd] > 0) & (Q[:, 4] < 7.6)) & ~((i > 180) & (i < 1270) & (rng.random(len(i)) < .6))
    emit(Q[ok], [("bush_a", .5, .8, 1.3), ("bush_b", .6, .8, 1.35), ("bush_c", .45, .8, 1.3), ("bush_d", .6, .8, 1.35), ("shrub_dense_a", .8, .9, 1.7), ("shrub_dense_b", .8, .9, 1.7), ("fern_royal", .9, .9, 1.5)])
    for s0, s1, step, la, n_ in ((60, JN, 13.0, (6.6, 10.5), 4.4), (JN + 5, len(CL) - 30, 5.2, (6.0, 8.0), 3.9), (JN + 5, len(CL) - 10, 5.6, (8.6, 15.0), 3.8)):      # maples: here and there on the way up, a tunnel in the woods after the bay
        Q, i, sd = along(step, *la, rng, s0, s1); ok = (mask(M2, Q[:, 0], Q[:, 1])[:, 0] > .5) & ~near_sign(Q[:, 0], Q[:, 1], 6.5, 4.5) & keep_village(Q[:, 0], Q[:, 1], 2.4) & ~((i > 180) & (i < 1270)) & (trunks.query(Q[:, :2])[0] > 2.3)
        Q = Q[ok]; keep = np.ones(len(Q), bool)
        for a, b in sorted(spatial.cKDTree(Q[:, :2]).query_pairs(n_)): keep[b] &= not keep[a]
        Q = Q[keep]; c = noise(Q[:, 0], Q[:, 1], 60, 31); emit(Q, [("maple_red", .4 + .9 * c, .95, 1.3), ("maple_orange", .9, .95, 1.35), ("maple_orange2", .9, .95, 1.35), ("maple_yellow", 1.15 - .8 * c, .95, 1.35)]); print("maples", s0, s1, len(Q))
    return add


def far_shore():
    """Firs and pines round the water beyond the planted strip: the wooded skyline across the bay"""
    sys.argv = ["x"]; sys.path.insert(0, os.path.join(ROOT, "world", "scripts")); import design_world as dw
    rng = np.random.default_rng(77); x, z = (np.array([-420.0, -1640.0])[:, None] + (rng.random((2, 26000)) - .5) * np.array([1150.0, 1250.0])[:, None]); s = dw.bay_sdf(x, z); d = KD.query(np.c_[x, z])[0]
    ok = (s > 7) & (s < 150) & (d > 128) & (rng.random(len(x)) < (.55 - .0022 * s)); x, z, d = x[ok], z[ok], d[ok]; keep = np.ones(len(x), bool)
    for a, b in sorted(spatial.cKDTree(np.c_[x, z]).query_pairs(4.6)): keep[b] &= not keep[a]
    Q = np.c_[x, z][keep]; s, sc = choose(Q, [("fir_tree_a", 1.2, .95, 1.4), ("fir_tree_b", 1., .95, 1.5), ("fir_tree_c", .6, .9, 1.3), ("pine_tree_b", .5, .9, 1.3), ("maple_orange", .22, .9, 1.3), ("maple_yellow", .22, .9, 1.3)], rng); print("far shore", len(Q))
    return ["%d,%.2f,0,%.2f,%.0f,%.3f" % (a, q[0], q[1], rng.random() * 360, b) for a, q, b in zip(s, Q, sc)]


TREES = ("fir_tree", "pine_tree", "sugi", "maple")
out, count = [], {}
for li, layer in enumerate(("canopy", "edge", "shrub", "fern", "floor", "verge", "rock", "debris")):
    P = np.fromfile(os.path.join(EX, "pcg", layer + ".f32"), np.float32).reshape(-1, 8).astype(float); rng = np.random.default_rng(900 + li); P = beyond(layer, P[P[:, 5] > 4.95], np.random.default_rng(1000 + li))   # nothing on the concrete apron behind the ditch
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
out += verges() + far_shore()
with open(os.path.join(EX, "forest.json"), "w", newline="\n") as f:
    f.write('{"format": "instances: flat [species index, x, y, z, yaw degrees, scale] (OpenGL axes, metres; y is set on the rendered terrain)",\n"species": %s,\n' % json.dumps(names))
    for k, key in enumerate(F[1:]): f.write('"%s": %s,\n' % (key, json.dumps([round(SP[n][k], 3) for n in names])))
    f.write('"kinds": %s,\n"instances": [%s]}\n' % (json.dumps([SP[n][4] for n in names]), ",\n".join(out)))
print(len(out), "instances"); print(count)
