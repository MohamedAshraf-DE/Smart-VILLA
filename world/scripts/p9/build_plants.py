"""Phase 9 ground cover: patches and single plants composed from Poly Haven scans (CC0).

  py -3.12 world/scripts/p9/build_plants.py [name ...]

A patch is a small group of clumps of one scan (one draw call), random in size, turn and lean. Every clump
keeps its own root as the wind pivot and the height along its stems as bending lever (wind_data.py), and the
light lost towards the ground is stored as occlusion. Far levels keep fewer, wider leaves and are thinned by
Blender's decimator. Output: assets/models/p9/<name>_lod0..2.glb
"""
import json, os, sys, tempfile
os.environ.setdefault("OPENCV_IO_ENABLE_OPENEXR", "1")
import cv2
import numpy as np
from scipy import ndimage
from scipy.spatial import cKDTree
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gltf_lite import Gltf, write_glb
from twigs import islands
from wind_data import pack
from build_conifers import blender, MODELS, OUT

# name: source, alpha map, nodes used, clumps, patch radius, scale range, triangles per level, normal bend to +Y
PLANTS = {
    "grass_low": ("grass_medium_01", "Alpha", [0, 1, 2, 7, 8, 10], 22, 0.66, (1.6, 2.5), (8000, 1900, 420), 0.45),
    "grass_tuft": ("grass_medium_02", "Alpha", [0, 1, 2, 3, 4], 12, 0.55, (1.4, 2.3), (8000, 1900, 420), 0.45),
    "grass_wild": ("grass_medium_01", "Alpha", [3, 4, 5, 8, 10], 34, 0.72, (1.7, 2.7), (8000, 1900, 420), 0.40),
    "celandine": ("celandine_01", "Alpha", [0, 1, 2, 3, 4], 24, 0.66, (1.5, 2.4), (8000, 1900, 420), 0.45),
    "periwinkle": ("periwinkle_plant", "opacity", [0, 1, 2, 3, 4], 18, 0.60, (1.2, 1.9), (8500, 2000, 450), 0.35),
    "meadow_a": ("p9src/grass_patch2", None, None, 1, 0.0, (0.85, 0.85), (7000, 1900, 460), 0.40),
    "meadow_b": ("p9src/grass_patch3", None, None, 1, 0.0, (0.85, 0.85), (6600, 1900, 460), 0.40),
    "fern_royal": ("p9src/cinnamon_fern", None, None, 1, 0.0, (0.75, 0.75), (3396, 2300, 1400), 0.25),
    "fern_stand": ("p9src/cinnamon_fern", None, None, 3, 0.62, (0.45, 0.75), (8200, 4600, 2300), 0.25),
    "shrub_dense_a": ("p9src/shrub_44", None, None, 1, 0.0, (1.05, 1.05), (12000, 3200, 900), 0.15),
    "shrub_dense_b": ("p9src/shrub_45", None, None, 1, 0.0, (1.05, 1.05), (12000, 3200, 900), 0.15),
    "herb": ("shrub_03", None, [0, 1, 2, 3], 8, 0.50, (0.9, 1.7), (5200, 1300, 300), 0.30),
    "fern_big": ("fern_02", None, [0], 1, 0.0, (1.5, 1.5), (2400, 800, 220), 0.30),
    "fern_mid": ("fern_02", None, [1], 1, 0.0, (1.35, 1.35), (2300, 800, 220), 0.30),
    "fern_group": ("fern_02", None, [1, 2, 3], 4, 0.55, (0.8, 1.4), (4200, 1300, 320), 0.30),
    "bush_a": ("shrub_02", None, [0], 1, 0.0, (1.0, 1.0), (7600, 1900, 420), 0.15),
    "bush_b": ("shrub_02", None, [1], 1, 0.0, (1.0, 1.0), (5300, 1600, 380), 0.15),
    "bush_c": ("shrub_02", None, [2], 1, 0.0, (1.0, 1.0), (7600, 1900, 420), 0.15),
    "bush_d": ("shrub_02", None, [3], 1, 0.0, (1.0, 1.0), (5300, 1600, 380), 0.15),
}


THIN = ("cinnamon_fern", "shrub_44", "shrub_45")     # atlases unwrapped triangle by triangle: leaves are dropped, never decimated


def textures(g, src, alpha, name, im):
    """Adds the maps of one material to the images; albedo and mask are joined into one PNG when the scan keeps them apart."""
    mt = next(m for m in g.g["materials"] if m["name"] == name); pb = mt["pbrMetallicRoughness"]; base = os.path.dirname(src) if "/" in src else ""
    uri = lambda t: os.path.relpath(os.path.join(MODELS, src, g.g["images"][g.g["textures"][t["index"]]["source"]]["uri"]), OUT).replace(os.sep, "/") if t else None
    r = dict(base=name + "_d", mask=bool(alpha) or mt.get("alphaMode", "OPAQUE") != "OPAQUE"); im[name + "_d"] = uri(pb["baseColorTexture"])
    if mt.get("normalTexture"): r["normal"] = name + "_n"; im[name + "_n"] = uri(mt["normalTexture"])
    if pb.get("metallicRoughnessTexture") and "shrub_4" not in src: r["arm"] = name + "_r"; im[name + "_r"] = uri(pb["metallicRoughnessTexture"])
    else: r["rough"] = 0.8
    if "cinnamon_fern" in src:                           # the cut-out was exported as black
        out = "cinnamon_fern_rgba.png"; c = cv2.imread(os.path.join(OUT, im[name + "_d"])); a = np.clip((c.max(2).astype(np.float32) - 8) * 12, 0, 255)
        i = ndimage.distance_transform_edt(a < 160, return_distances=False, return_indices=True); c = c[i[0], i[1]]; cv2.imwrite(os.path.join(OUT, out), np.dstack([c, a.astype(np.uint8)])); im[name + "_d"] = out; r["mask"] = True
    if alpha:
        out = src + "_rgba.png"
        if not os.path.exists(os.path.join(OUT, out)):
            c = cv2.imread(os.path.join(OUT, im[name + "_d"])); a = cv2.imread(os.path.join(MODELS, src, "textures", "%s_%s_2k.jpg" % (src, alpha)), 0)
            i = ndimage.distance_transform_edt(a < 60, return_distances=False, return_indices=True); c = c[i[0], i[1]]
            cv2.imwrite(os.path.join(OUT, out), np.dstack([c, a]))
        im[name + "_d"] = out
    return r


def merged(prims):
    """All primitives of a mesh in one vertex list, with the material index per triangle."""
    o = dict(P=[], N=[], UV=[], I=[], M=[]); n = 0; names = []
    for name, m in prims:
        for k in ("P", "N", "UV"): o[k].append(m[k])
        o["I"].append(m["I"] + n); n += len(m["P"]); names.append(name); o["M"].append(np.full(len(m["I"]), len(names) - 1))
    return {k: np.concatenate(v) for k, v in o.items()}, names


def build(name):
    src, alpha, ids, count, R, (s0, s1), tris, up = PLANTS[name]; g = Gltf(os.path.join(MODELS, src, os.path.basename(src) + ".gltf")); rng = np.random.default_rng(sum(map(ord, name)))
    nodes = [n for n in g.g["nodes"] if "mesh" in n]; plants = []
    for i in ids if ids is not None else range(len(nodes)):
        m, names = merged(g.mesh(nodes[i])); P = m["P"].astype(np.float64); lo = P[:, 1] < P[:, 1].min() + 0.15 * np.ptp(P[:, 1])
        P = P - np.array([np.median(P[lo, 0]), 0, np.median(P[lo, 2])]); w_ = np.unique(np.round(P * 20000).astype(np.int64), axis=0, return_inverse=True)[1].ravel(); k, l = islands(w_[m["I"]], w_.max() + 1); l = l[w_]; plants.append(dict(m, P=P, part=l, k=k))
    pts = []                                                     # spread clumps: best of several tries, denser in the middle
    for _ in range(count):
        c = [rng.normal(0, R * 0.5, 2) for _ in range(12)]; c = [x for x in c if np.hypot(*x) <= R] or [np.zeros(2)]
        pts.append(max(c, key=lambda x: min([np.hypot(*(x - q)) for q in pts] or [1])))
    if count == 1: pts = [np.zeros(2)]
    o = dict(P=[], N=[], UV=[], I=[], M=[], part=[], clump=[]); nv = np_ = 0; roots, height = [], []
    for j, c in enumerate(pts):
        p = plants[rng.integers(len(plants))]; s = rng.uniform(s0, s1) * (1 - 0.25 * min(np.hypot(*c) / max(R, 1e-3), 1) if R else 1); a = rng.uniform(0, 6.283); t = rng.normal(0, 0.07 if R else 0, 2)
        ca, sa = np.cos(a), np.sin(a); Ry = np.array([[ca, 0, sa], [0, 1, 0], [-sa, 0, ca]]); T = np.array([[1, t[0], 0], [-t[0], 1, -t[1]], [0, t[1], 1]]) @ Ry
        root = np.array([c[0], 0, c[1]]); P = s * (T @ p["P"].T).T + root; N = (T @ p["N"].T).T
        o["P"].append(P); o["N"].append(N); o["UV"].append(p["UV"]); o["I"].append(p["I"] + nv); o["M"].append(p["M"]); o["part"].append(p["part"] + np_); o["clump"].append(np.full(len(P), j)); nv += len(P); np_ += p["k"]; roots.append(root); height.append(np.percentile(P[:, 1], 99))
    o = {k: np.concatenate(v) for k, v in o.items()}; roots = np.array(roots); H = float(np.percentile(o["P"][:, 1], 99)); height = np.array(height)
    # attachment of every leaf / blade: its vertex nearest to the clump's root
    d = np.linalg.norm(o["P"] - roots[o["clump"]], axis=1); order = np.lexsort((d, o["part"])); first = np.r_[True, np.diff(o["part"][order]) > 0]; att = np.zeros((o["part"].max() + 1, 3)); att[o["part"][order][first]] = o["P"][order][first]
    tmp = tempfile.mkdtemp(prefix="p9_"); job, jobs = dict(), []
    for li, (keep, grow) in enumerate(((1.0, 1.0), (0.62, 1.2), (0.34, 1.65))):
        thin = any(t in src for t in THIN)
        if thin: keep = min(1.0, tris[li] / len(o["I"])); grow = min(0.97 * keep ** -0.5, 3.0) if keep < 1 else 1.0
        kp = rng.random(len(att)) < keep if len(att) > 12 else np.ones(len(att), bool); P = att[o["part"]] + (o["P"] - att[o["part"]]) * np.array([grow, 1 + (grow - 1) * .35, grow]) if len(att) > 12 else o["P"]
        sel = kp[o["part"][o["I"][:, 0]]]
        for mi in range(len(names)):
            I = o["I"][sel & (o["M"] == mi)]
            if not len(I): continue
            u = np.unique(I); r = np.zeros(len(P), np.int64); r[u] = np.arange(len(u)); k = len(jobs)
            job.update({"P%d" % k: P[u], "I%d" % k: r[I], "UV%d" % k: o["UV"][u], "ratio%d" % k: 1.0 if thin else min(1.0, tris[li] / sel.sum())}); jobs.append((li, mi, cKDTree(P[u]), u))
    job["count"] = len(jobs); np.savez(os.path.join(tmp, "w.npz"), **job); blender("wood", os.path.join(tmp, "w.npz"), os.path.join(tmp, "o.npz")); W = np.load(os.path.join(tmp, "o.npz")); im = {}; mats = [textures(g, src, alpha, n, im) for n in names]; cnt = []
    for li in range(3):
        parts = []
        for k, (l2, mi, tree, u) in enumerate(jobs):
            if l2 != li: continue
            P, I = W["P%d" % k].astype(np.float64), W["I%d" % k]; j = u[tree.query(P)[1]]; cl = o["clump"][j]; N = o["N"][j].copy(); N[N[:, 1] < 0] *= -1
            N = N * (1 - up) + np.array([0, up, 0]); N /= np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-6); h = np.linalg.norm(P - roots[cl], axis=1)
            rr = np.hypot(P[:, 0], P[:, 2]) / max(np.hypot(P[:, 0], P[:, 2]).max(), 1e-3); y = np.clip(P[:, 1] / max(H, 1e-3), 0, 1); ao = np.clip(0.38 + 0.62 * np.maximum(y ** 0.8, 0.55 * rr ** 2), 0, 1)
            ph = (np.sin(cl * 12.9898 + 3.3) * 43758.5453) % 1.0
            parts.append((dict(name="%s_%d_leaf" % (name, mi), double=True, **mats[mi]), dict(P=P.astype(np.float32), N=N, UV=W["UV%d" % k], I=I, **pack(roots[cl], ph, h, ao))))
        write_glb(os.path.join(OUT, "%s_lod%d.glb" % (name, li)), parts, im); cnt.append(sum(len(m["I"]) for _, m in parts))
    rp = os.path.join(OUT, "plants.json"); J = json.load(open(rp)) if os.path.exists(rp) else {}; J[name] = dict(source=src, height=round(H, 3), radius=round(float(np.percentile(np.hypot(o["P"][:, 0], o["P"][:, 2]), 98)), 3), lods=cnt); json.dump(J, open(rp, "w"), indent=1); print(name, J[name], flush=True)


if __name__ == "__main__":
    for n in sys.argv[1:] or PLANTS: build(n)
