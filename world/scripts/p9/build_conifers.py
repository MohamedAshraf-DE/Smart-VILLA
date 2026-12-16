"""Phase 9 conifers: photoscanned Poly Haven firs and pines (CC0, 0.4 - 7 M triangles each) rebuilt for real time.

  py -3.12 world/scripts/p9/build_conifers.py [fir_tree fir_sapling pine_tree pine_sapling]

Per asset (one at a time):  twigs.py recovers the twig prototypes and the exact place of every copy;
Blender bakes each prototype from two sides (albedo + alpha, normals) into one atlas and thins the wood;
every copy becomes bent cards at its original position. Branch pivots, hinge weights and crown occlusion go
into the vertices (wind_data.py). Output: assets/models/p9/<variant>_lod0..2.glb, <variant>_bb.glb, report.json
"""
import json, os, subprocess, sys, tempfile, math
import numpy as np
from scipy import ndimage
from scipy.spatial import cKDTree
os.environ.setdefault("OPENCV_IO_ENABLE_OPENEXR", "1")      # before cv2 loads
import cv2
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gltf_lite import Gltf, write_glb
from twigs import recover, join, geometry, islands
from wind_data import branch_graph, pack, crown_ao, tubes

HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
MODELS = os.path.join(ROOT, "assets", "models"); OUT = os.path.join(MODELS, "p9")
BLENDER = os.environ.get("BLENDER", "C:/Program Files/Blender Foundation/Blender 5.2/blender.exe")
ATLAS = 2048
ASSETS = dict(
    fir_tree=dict(src="fir_tree_01", alpha="twig_alpha", twig="twig"), fir_sapling=dict(src="fir_sapling_medium", alpha="twigs_alpha", twig="twigs"),
    pine_tree=dict(src="pine_tree_01", alpha="twig_alpha", twig="twig"), pine_sapling=dict(src="pine_sapling_medium", alpha="twig_alpha", twig="twig"))


def blender(mode, job, out):
    r = subprocess.run([BLENDER, "-b", "--factory-startup", "--python", os.path.join(HERE, "bake_blender.py"), "--", mode, job, out], capture_output=True, text=True)
    if "P9BAKE done" not in r.stdout: raise RuntimeError(r.stdout[-3000:] + r.stderr[-2000:])


def exr(p):
    a = cv2.imread(p, cv2.IMREAD_UNCHANGED).astype(np.float32); return a[..., [2, 1, 0, 3]]


def srgb(x): return np.where(x <= 0.0031308, x * 12.92, 1.055 * np.maximum(x, 1e-9) ** (1 / 2.4) - 0.055)


def unpremultiply(a):
    rgb = a[..., :3] / np.maximum(a[..., 3:], 1e-4); rgb[a[..., 3] < 0.02] = 0; return rgb, a[..., 3]


def dilate(rgb, al, it=48):
    """Colour of the nearest covered texel outside the cut-out: no dark fringes in the mip levels."""
    idx = ndimage.distance_transform_edt(al < 0.05, return_distances=False, return_indices=True); return rgb[idx[0], idx[1]]


def save(path, a): cv2.imwrite(path, (np.clip(a[..., [2, 1, 0] + ([3] if a.shape[2] == 4 else [])], 0, 1) * 255 + .5).astype(np.uint8))


def frame_of(P, rootp):
    """Twig frame: x along the twig from its root, z the thinnest direction."""
    c = P.mean(0) - rootp; x = c / np.linalg.norm(c); Q = P - P.mean(0); Q = Q - np.outer(Q @ x, x)
    w, v = np.linalg.eigh(Q.T @ Q); y = v[:, 2] - (v[:, 2] @ x) * x; y /= np.linalg.norm(y); return np.array([x, y, np.cross(x, y)])


def shelf(sizes, res, pad=6):
    """Largest common scale (px / m) at which all tiles fit a res x res atlas; -> scale, [(x, y, w, h)]"""
    def pack_(s):
        o = sorted(range(len(sizes)), key=lambda i: -sizes[i][1]); x = y = row = 0; r = [None] * len(sizes)
        for i in o:
            w, h = math.ceil(sizes[i][0] * s) + 2 * pad, math.ceil(sizes[i][1] * s) + 2 * pad
            if w > res: return None
            if x + w > res: x, y, row = 0, y + row, 0
            if y + h > res: return None
            r[i] = (x + pad, y + pad, w - 2 * pad, h - 2 * pad); x += w; row = max(row, h)
        return r
    lo, hi = 10.0, 6000.0
    for _ in range(40):
        m = (lo + hi) / 2
        if pack_(m): lo = m
        else: hi = m
    return lo, pack_(lo)


def grid_card(Q, ext, nx, ny):
    """Card over ext (x0, x1, y0, y1) in the view plane, bent to the mean depth of the points Q."""
    xs, ys = np.linspace(ext[0], ext[1], nx + 1), np.linspace(ext[2], ext[3], ny + 1); gx, gy = np.meshgrid(xs, ys)
    sx, sy = (ext[1] - ext[0]) / nx * .6, (ext[3] - ext[2]) / ny * .6; S = Q[np.linspace(0, len(Q) - 1, min(len(Q), 1500)).astype(int)]
    w = np.exp(-((gx.ravel()[:, None] - S[:, 0]) / sx) ** 2 - ((gy.ravel()[:, None] - S[:, 1]) / sy) ** 2) + 1e-6
    z = (w @ S[:, 2]) / w.sum(1); P = np.c_[gx.ravel(), gy.ravel(), z]
    uv = np.c_[(P[:, 0] - ext[0]) / (ext[1] - ext[0]), (P[:, 1] - ext[2]) / (ext[3] - ext[2])]; F = []
    for j in range(ny):
        for i in range(nx):
            a = j * (nx + 1) + i; F += [(a, a + 1, a + nx + 2), (a, a + nx + 2, a + nx + 1)]
    return P, uv, np.array(F)


def build(aid):
    A = ASSETS[aid]; src = A["src"]; g = Gltf(os.path.join(MODELS, src, src + ".gltf")); texdir = "../%s/textures/" % src; tdir = os.path.join(MODELS, src, "textures")
    nodes = [n for n in g.g["nodes"] if "mesh" in n]; trees = [dict(g.mesh(n)) for n in nodes]; tn = next(k for k in trees[0] if k.endswith(A["twig"]))
    tw, vs = recover([t[tn] for t in trees]); types, placed = join(vs, tw.proto); keys = list(types); tmp = tempfile.mkdtemp(prefix="p9_"); os.makedirs(OUT, exist_ok=True)
    # wood of every variant: the trunk is the part that reaches the ground; the rest are branches
    wood = []
    for t in trees:
        parts = [(n, m) for n, m in t.items() if n != tn]; tr = next((i for i, (n, m) in enumerate(parts) if "trunk" in n), None)
        if tr is None:                                   # saplings: trunk and branches share one mesh, the largest part is the trunk
            n, m = parts[0]; key = np.round(m["P"] * 5000).astype(np.int64); _, w = np.unique(key, axis=0, return_inverse=True); k, l = islands(w.ravel()[m["I"]], w.max() + 1)
            fl = l[w.ravel()[m["I"][:, 0]]]; y = m["P"][m["I"][:, 0], 1]; big = max(range(k), key=lambda q: np.ptp(y[fl == q]) if (fl == q).sum() > 100 else 0)
            parts = [(n, dict(m, I=m["I"][fl == big])), (n, dict(m, I=m["I"][fl != big]))] + parts[1:]; tr = 0
        trunk = parts.pop(tr); wood.append((trunk, parts))
    # twig roots: the prototype point closest to the wood over many copies
    protos = []
    for k in keys:
        P, N, UV = geometry(types[k], tw.proto); dist = np.zeros(0); cand = P[np.linspace(0, len(P) - 1, 3000).astype(int)]; score = np.zeros(len(cand)); c = 0
        for v, (trunk, br) in enumerate(wood):
            wt = cKDTree(np.concatenate([trunk[1]["P"][np.unique(trunk[1]["I"])]] + [m["P"][np.unique(m["I"])] for _, m in br]))
            for t, s, R, tt in [x for x in placed[v] if x[0] == k][::9]: score += wt.query(s * (R @ cand.T).T + tt)[0]; c += 1
        r = cand[np.argmin(score)]; F = frame_of(P, r); protos.append(dict(root=r, F=F, P=(P - r) @ F.T, N=N @ F.T, UV=UV))
        print("  twig %d: %d tris, %.2f x %.2f x %.2f m, %d copies, root gap %.3f m" % (len(protos), len(P) // 3, *np.ptp(protos[-1]["P"], 0), sum(x[0] == k for p in placed for x in p), score.min() / max(c, 1)))
    # two views per prototype: a = from above its plane, b = from its side
    V = [np.eye(3), np.array([[1, 0, 0], [0, 0, 1.0], [0, -1.0, 0]])]; tiles = []
    for p in protos:
        for M in V:
            Q = p["P"] @ M.T; a, b = np.percentile(Q, 0.05, 0), np.percentile(Q, 99.95, 0); tiles.append(dict(Q=Q, N=p["N"] @ M.T, UV=p["UV"], ext=(a[0] - .004, b[0] + .004, a[1] - .004, b[1] + .004)))
    sc, rc = shelf([(t["ext"][1] - t["ext"][0], t["ext"][3] - t["ext"][2]) for t in tiles], ATLAS); SS = 2
    tex = lambda n: next(f for f in sorted(os.listdir(tdir)) if f.startswith(src + "_" + n + "_"))
    job = dict(count=len(tiles), base=os.path.join(tdir, tex(A["twig"] + "_diff")), alpha=os.path.join(tdir, tex(A["alpha"])))
    for i, (t, r) in enumerate(zip(tiles, rc)):
        e = t["ext"]; job.update({"P%d" % i: t["Q"], "N%d" % i: t["N"], "UV%d" % i: np.c_[t["UV"][:, 0], 1 - t["UV"][:, 1]],
                                  "view%d" % i: [r[2] * SS, r[3] * SS, (e[0] + e[1]) / 2, (e[2] + e[3]) / 2, e[1] - e[0]]})
    np.savez(os.path.join(tmp, "t.npz"), **job); blender("twigs", os.path.join(tmp, "t.npz"), tmp)
    al, nr, cv = np.zeros((ATLAS, ATLAS, 3), np.float32), np.zeros((ATLAS, ATLAS, 3), np.float32), np.zeros((ATLAS, ATLAS), np.float32)
    for i, r in enumerate(rc):
        box = (slice(r[1], r[1] + r[3]), slice(r[0], r[0] + r[2]))
        a = cv2.resize(exr(os.path.join(tmp, "t%d_albedo.exr" % i)), (r[2], r[3]), interpolation=cv2.INTER_AREA); n = cv2.resize(exr(os.path.join(tmp, "t%d_normal.exr" % i)), (r[2], r[3]), interpolation=cv2.INTER_AREA)
        al[box], cv[box] = unpremultiply(a); nr[box], _ = unpremultiply(n)
    al = dilate(al, cv); nr = dilate(nr, cv)
    # thin needles cover part of a texel: lift the coverage so the 0.5 alpha test keeps their true width
    save(os.path.join(OUT, aid + "_twigs_diff.png"), np.dstack([srgb(al), np.clip(cv * 1.35, 0, 1)])); save(os.path.join(OUT, aid + "_twigs_nor.png"), nr)
    images = dict(tw=aid + "_twigs_diff.png", twn=aid + "_twigs_nor.png"); report = {}
    uvr = [(r[0] / ATLAS, r[1] / ATLAS, r[2] / ATLAS, r[3] / ATLAS) for r in rc]
    for v, (trunk, br) in enumerate(wood):
        vid = "%s_%s" % (aid, "abc"[v]); TP = trunk[1]["P"][np.unique(trunk[1]["I"])]; H = None
        bP = np.concatenate([m["P"] for _, m in br]); off = np.cumsum([0] + [len(m["P"]) for _, m in br]); bI = np.concatenate([m["I"] + o for (_, m), o in zip(br, off)])
        lab, top, root, phase = branch_graph(TP.astype(np.float64), bP.astype(np.float64), bI); bt = cKDTree(bP)
        ys = np.linspace(TP[:, 1].min(), TP[:, 1].max(), 24); ax = np.array([TP[np.abs(TP[:, 1] - y) < .5][:, [0, 2]].mean(0) for y in ys])
        axis = lambda y: np.c_[np.interp(y, ys, ax[:, 0]), np.interp(y, ys, ax[:, 1])]; base = np.array([ax[0, 0], TP[:, 1].min() + 0.1, ax[0, 1]])
        # place the cards
        T = []
        for k, s, R, t in placed[v]:
            p = protos[keys.index(k)]; rw = s * (R @ p["root"]) + t; d, j = bt.query(rw); b = top[lab[j]]; c = s * (R @ (p["root"] + p["P"].mean(0) @ p["F"])) + t
            T.append((keys.index(k), s, R, t, rw, b if d < .5 else -1, c, s * s * np.prod(np.ptp(p["P"], 0)[:2])))
        C = np.array([x[6] for x in T]); ao = crown_ao(C, np.array([x[7] for x in T]), axis(C[:, 1])); rnd = np.random.default_rng(5 + v); order = rnd.permutation(len(T))
        ratio = [dict(n=(3, 2), side=(3, 1), keep=1.0, grow=1.0), dict(n=(1, 1), side=(1, 1), keep=0.75, grow=1.14), dict(n=(1, 1), side=None, keep=0.50, grow=1.38)]
        lods = []
        for L in ratio:
            o = dict(P=[], N=[], UV=[], I=[], pv=[], ph=[], hg=[], ao=[]); nv = 0; cards = {}
            for q in order[:int(len(T) * L["keep"])]:
                ti, s, R, t, rw, b, c, _ = T[q]; p = protos[ti]
                for w, M in enumerate(V):
                    seg = L["n"] if w == 0 else L["side"]
                    if seg is None: continue
                    if (ti, w) not in cards: cards[(ti, w)] = grid_card(tiles[ti * 2 + w]["Q"], tiles[ti * 2 + w]["ext"], *seg)
                    cp, cu, cf = cards[(ti, w)]; W = s * L["grow"]; X = (R @ (p["F"].T @ (M.T @ cp.T))).T * W + rw; nm = R @ (p["F"].T @ (M.T @ np.array([0, 0, 1.0])))
                    out = X - np.c_[axis(X[:, 1])[:, 0], X[:, 1] - 0.9, axis(X[:, 1])[:, 1]]; out /= np.linalg.norm(out, axis=1, keepdims=True); sg = 1.0 if nm @ out.mean(0) >= 0 else -1.0
                    n_ = 0.55 * sg * nm + 0.75 * out; n_ /= np.linalg.norm(n_, axis=1, keepdims=True); u = uvr[ti * 2 + w]
                    o["P"].append(X); o["N"].append(n_); o["UV"].append(np.c_[u[0] + cu[:, 0] * u[2], u[1] + (1 - cu[:, 1]) * u[3]]); o["I"].append((cf if sg > 0 else cf[:, ::-1]) + nv); nv += len(X)
                    o["pv"].append(np.repeat([root[b] if b >= 0 else rw], len(X), 0)); o["ph"].append(np.full(len(X), phase[b] if b >= 0 else phase[q % len(phase)]))
                    o["hg"].append(np.maximum(0, (cp @ M)[:, 0]) * s); o["ao"].append(np.full(len(X), ao[q]))
            o = {k: np.concatenate(x) for k, x in o.items()}; lods.append(o)
        # wood levels
        wl = [(trunk[0], trunk[1], (6000, 1100, 260)), ] + [(n, m, (int(min(len(m["I"]), 9000)), 0, 0) if "dead" not in n else (2200, 0, 0)) for n, m in br]; job = dict(); jobs = []
        for li in range(3):
            for n, m, tg in wl:
                if not tg[li] or not len(m["I"]): continue
                k = len(jobs); used = np.unique(m["I"]); rm = np.zeros(len(m["P"]), np.int64); rm[used] = np.arange(len(used)); P = m["P"][used]; uv = m["UV"]
                if uv is None: a = axis(P[:, 1]); uv = np.c_[np.arctan2(P[:, 2] - a[:, 1], P[:, 0] - a[:, 0]) / math.pi * 1.0, P[:, 1] / 1.1]; cyl = True
                else: uv = uv[used]; cyl = False
                job.update({"P%d" % k: P, "I%d" % k: rm[m["I"]], "UV%d" % k: uv, "ratio%d" % k: min(1.0, tg[li] / len(m["I"]))}); jobs.append((li, n, cyl))
        job["count"] = len(jobs); np.savez(os.path.join(tmp, "w.npz"), **job); blender("wood", os.path.join(tmp, "w.npz"), os.path.join(tmp, "wo.npz")); Wd = np.load(os.path.join(tmp, "wo.npz"))
        tris = []; move = lambda P: (P - np.array([base[0], 0, base[2]]) - np.array([0, base[1] - 0.1, 0])).astype(np.float32); imgs = {k: os.path.join(OUT, f) for k, f in images.items()}; full = []
        for li, o in enumerate(lods):
            parts = [(dict(name=aid + "_twig_leaf", base="tw", normal="twn", mask=True, double=True, rough=0.62),
                      dict(P=move(o["P"]), N=o["N"], UV=o["UV"], I=o["I"], **pack(move(o["pv"]), o["ph"], o["hg"], o["ao"])))]
            for k, (l2, n, cyl) in enumerate(jobs):
                if l2 != li: continue
                P, N, UV, I = (Wd["%s%d" % (c, k)] for c in ("P", "N", "UV", "I")); short = "bark" if cyl else n.replace(src + "_", "")
                mt = next(x for x in g.g["materials"] if x["name"] == n); pb = mt["pbrMetallicRoughness"]; short = "bark" if cyl else short
                for c, tx in (("d", pb.get("baseColorTexture")), ("n", mt.get("normalTexture")), ("r", pb.get("metallicRoughnessTexture"))):
                    images[short + c] = "../%s/%s" % (src, g.g["images"][g.g["textures"][tx["index"]]["source"]]["uri"])
                if n == trunk[0] and len(P) and np.ptp(P[:, 1]) > 0.8 * np.ptp(TP[:, 1]): pv, ph = np.zeros_like(P), np.full(len(P), -1.0)
                else: j = bt.query(P)[1]; b = top[lab[j]]; pv, ph = move(root[b]), phase[b]
                a_ = axis(P[:, 1]); rr = np.hypot(P[:, 0] - a_[:, 0], P[:, 2] - a_[:, 1]); wa = np.clip(0.45 + 0.55 * cKDTree(C).query(P, k=min(8, len(C)))[0].mean(1) / 1.6, 0, 1)
                parts.append((dict(name=aid + "_" + short, base=short + "d", normal=short + "n", arm=short + "r"), dict(P=move(P), N=N, UV=UV, I=I, **pack(pv, ph, np.zeros(len(P)), wa))))
            if li:
                w = tubes(bP.astype(np.float64), bI, lab, root, (0, 1800, 480)[li], (0, 3, 2)[li]); b = top[w["part"]]; n = br[0][0]
                mt = next(x for x in g.g["materials"] if x["name"] == n); pb = mt["pbrMetallicRoughness"]
                for c, tx in (("d", pb["baseColorTexture"]), ("n", mt["normalTexture"]), ("r", pb["metallicRoughnessTexture"])): images["wood" + c] = "../%s/%s" % (src, g.g["images"][g.g["textures"][tx["index"]]["source"]]["uri"])
                parts.append((dict(name=aid + "_wood", base="woodd", normal="woodn", arm="woodr"), dict(P=move(w["P"]), N=w["N"], UV=w["UV"], I=w["I"], **pack(move(root[b]), phase[b], np.zeros(len(b)), np.full(len(b), 0.7)))))
            write_glb(os.path.join(OUT, "%s_lod%d.glb" % (vid, li)), parts, {k: f for k, f in images.items()}); tris.append(sum(len(m["I"]) for _, m in parts))
            if li == 0: full = parts
        # impostor: two perpendicular views of the finished near level, albedo x occlusion, with normals
        P = np.concatenate([m["P"] for _, m in full]); H = float(P[:, 1].max()); half = float(np.abs(P[:, [0, 2]]).max()) * 1.01; span = H * 1.01; rw_, rh = 512, 1024
        job = dict(count=len(full), angles=[0.0, math.pi / 2], frame=[rw_ * 2, rh * 2, 0.0, span / 2, 2 * half])
        sx = 2 * half; asp = span / sx; job["frame"] = [rw_ * 2, int(rw_ * 2 * asp), 0.0, span / 2, sx]
        path = lambda k: os.path.normpath(os.path.join(OUT, images[k]))
        for k, (mt, m) in enumerate(full):
            job.update({"P%d" % k: m["P"], "N%d" % k: m["N"], "UV%d" % k: np.c_[m["UV"][:, 0], 1 - m["UV"][:, 1]], "I%d" % k: m["I"], "C%d" % k: np.repeat(m["W2"][:, 1:2], 3, 1), "base%d" % k: path(mt["base"]), "alpha%d" % k: os.path.join(tmp, "al.png") if mt.get("mask") else ""})
        cv2.imwrite(os.path.join(tmp, "al.png"), (np.clip(cv * 1.35, 0, 1) * 255).astype(np.uint8)); np.savez(os.path.join(tmp, "v.npz"), **job); blender("views", os.path.join(tmp, "v.npz"), tmp)
        Aa, An = np.zeros((rh, rw_ * 2, 4), np.float32), np.zeros((rh, rw_ * 2, 3), np.float32)
        for w in range(2):
            b_ = (slice(None), slice(w * rw_, (w + 1) * rw_)); a = cv2.resize(exr(os.path.join(tmp, "v%d_albedo.exr" % w)), (rw_, rh), interpolation=cv2.INTER_AREA); n = cv2.resize(exr(os.path.join(tmp, "v%d_normal.exr" % w)), (rw_, rh), interpolation=cv2.INTER_AREA)
            rgb, aa = unpremultiply(a); nn, _ = unpremultiply(n); Aa[b_] = np.dstack([srgb(dilate(rgb, aa)), aa]); An[b_] = dilate(nn, aa)
        save(os.path.join(OUT, vid + "_bb_diff.png"), Aa); save(os.path.join(OUT, vid + "_bb_nor.png"), An)
        P, N, UV, I = [], [], [], []
        for w, ang in enumerate((0.0, math.pi / 2)):
            c, s = math.cos(ang), math.sin(ang); right = np.array([c, 0, s]); fn = np.array([-s, 0, c])
            for sd in (1, -1):
                o_ = len(P)
                for x, y in ((-1, 0), (1, 0), (1, 1), (-1, 1)):
                    P.append(right * x * half + np.array([0, y * span, 0])); n = right * x * .55 + fn * sd * .6 + np.array([0, .5, 0]); N.append(n / np.linalg.norm(n)); UV.append(((w + (x + 1) / 2) / 2, 1 - y))
                I += [(o_, o_ + 1, o_ + 2), (o_, o_ + 2, o_ + 3)] if sd > 0 else [(o_ + 2, o_ + 1, o_), (o_ + 3, o_ + 2, o_)]
        write_glb(os.path.join(OUT, vid + "_bb.glb"), [(dict(name=vid + "_billboard_leaf", base="b", normal="n", mask=True, rough=0.8), dict(P=np.array(P), N=np.array(N), UV=np.array(UV), I=np.array(I)))], dict(b=vid + "_bb_diff.png", n=vid + "_bb_nor.png"))
        report[vid] = dict(source="Poly Haven " + src, height=round(H, 2), width=round(2 * half, 2), source_tris=int(sum(len(m["I"]) for m in trees[v].values())), twigs=len(T), branches=int(len(np.unique(top))), lods=tris,
                           trunk=round(float(np.percentile(np.hypot(*(TP[np.abs(TP[:, 1] - TP[:, 1].min() - 1.2) < .2][:, [0, 2]] - axis(np.array([TP[:, 1].min() + 1.2]))).T), 80)), 3))
        print(" ", vid, report[vid], flush=True)
    rp = os.path.join(OUT, "report.json"); R = json.load(open(rp)) if os.path.exists(rp) else {}; R.update(report); json.dump(R, open(rp, "w"), indent=1)


if __name__ == "__main__":
    for a in sys.argv[1:] or ASSETS:
        print("==", a, flush=True); build(a)
