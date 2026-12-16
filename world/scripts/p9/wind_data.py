"""Animation data for the hierarchical wind (Phase 9), after Pivot Painter 2's idea: every vertex knows the
pivot it turns about. Stored as three extra texture coordinate sets, read by ModelLoader / instance.glsl:

  W0 = (pivot.x, pivot.y)   root of the branch, object space metres at scale 1
  W1 = (pivot.z, phase)     stable branch id in [0, 1); < 0: part of the trunk (no branch motion)
  W2 = (hinge, ao)          metres from the twig's attachment, times its flexibility; baked crown occlusion 0..1
"""
import numpy as np
from scipy.spatial import cKDTree
from twigs import islands


def branch_graph(trunkP, P, I, touch=0.10):
    """First-order branch of every branch vertex: (part label per vertex, root position per part, phase per part)."""
    key = np.round(P * 5000).astype(np.int64); _, w = np.unique(key, axis=0, return_inverse=True); w = w.ravel()
    k, l = islands(w[I], w.max() + 1); lab = l[w]
    used = np.unique(lab[I.ravel()]); remap = np.full(k, -1); remap[used] = np.arange(len(used)); lab = remap[lab]; k = len(used)
    d, _ = cKDTree(trunkP).query(P); parent = np.full(k, -2); root = np.zeros((k, 3)); size = np.zeros(k)
    order = np.argsort(lab, kind="stable"); cut = np.searchsorted(lab[order], np.arange(k + 1)); idx = [order[cut[i]:cut[i + 1]] for i in range(k)]
    for i, v in enumerate(idx):
        size[i] = np.linalg.norm(np.ptp(P[v], 0)); j = v[np.argmin(d[v])]; root[i] = P[j]
        if d[j] < touch: parent[i] = -1
    tree = cKDTree(P)
    for i in np.argsort(-size):                                   # side branches hang on the nearest larger part
        if parent[i] != -2: continue
        dd, jj = tree.query(P[idx[i]], k=12, distance_upper_bound=0.6)
        ok = np.isfinite(dd); ok[ok] &= (lab[jj[ok]] != i) & (size[lab[jj[ok]]] >= size[i])
        if ok.any():
            a = np.where(ok, dd, 9.0); q = np.unravel_index(np.argmin(a), a.shape); parent[i] = lab[jj[q]]
        else: parent[i] = -1
    top = np.arange(k)
    for _ in range(8):
        up = parent[top]; top = np.where(up >= 0, up, top)
    phase = np.modf(np.sin(np.arange(k) * 12.9898 + 4.1) * 43758.5453)[0] % 1.0
    return lab, top, root, phase


def tubes(P, I, lab, root, budget, seg):
    """Far wood: the largest branches as three-sided tapered tubes along their centre lines (a decimator turns thin
    branches into sheets). -> dict(P, N, UV, I, part), at most `budget` triangles."""
    used = np.unique(I); order = used[np.argsort(lab[used], kind="stable")]; k = len(root); cut = np.searchsorted(lab[order], np.arange(k + 1))
    size = np.array([np.linalg.norm(np.ptp(P[order[cut[i]:cut[i + 1]]], 0)) if cut[i + 1] > cut[i] else 0 for i in range(k)])
    oP, oN, oU, oI, oB = [], [], [], [], []; n = 0
    for b in np.argsort(-size)[:budget // (6 * seg)]:
        v = P[order[cut[b]:cut[b + 1]]]
        if len(v) < 6 or size[b] < 0.15: continue
        d = np.linalg.norm(v - root[b], axis=1); e = np.linspace(0, d.max(), seg + 1); w = max(e[1] * 0.18, 0.02); C, r = [], []
        for x in e:
            m = np.abs(d - x) < w
            while m.sum() < 4: w *= 1.6; m = np.abs(d - x) < w
            C.append(v[m].mean(0))
        C = np.array(C); t = np.gradient(C, axis=0); t /= np.maximum(np.linalg.norm(t, axis=1, keepdims=True), 1e-6)
        for j, x in enumerate(e):
            q = v[np.abs(d - x) < max(w, 0.02)] - C[j]; q = q - np.outer(q @ t[j], t[j]); r.append(np.percentile(np.linalg.norm(q, axis=1), 60))
        r = np.minimum.accumulate(np.clip(r, 0.003, 0.06)); r[-1] *= 0.5
        a = np.cross(t, [0.0, 1.0, 0.0]); a /= np.maximum(np.linalg.norm(a, axis=1, keepdims=True), 1e-6); c = np.cross(t, a)
        for j in range(seg + 1):
            for q in range(4):
                h = q * 2 * np.pi / 3; nn = np.cos(h) * a[j] + np.sin(h) * c[j]; oP.append(C[j] + nn * r[j] * 1.15); oN.append(nn); oU.append((q / 3, e[j] / 0.8)); oB.append(b)
        for j in range(seg):
            for q in range(3):
                x = n + j * 4 + q; oI += [(x, x + 1, x + 5), (x, x + 5, x + 4)]
        n += (seg + 1) * 4
    return dict(P=np.array(oP), N=np.array(oN), UV=np.array(oU), I=np.array(oI), part=np.array(oB))


def pack(pivot, phase, hinge, ao):
    f = np.float32
    return dict(W0=np.c_[pivot[:, 0], pivot[:, 1]].astype(f), W1=np.c_[pivot[:, 2], phase].astype(f), W2=np.c_[hinge, ao].astype(f))


def crown_ao(centre, area, axis_xz, lo=0.32):
    """Occlusion of foliage elements by the foliage above and outside them (directional density), 1 at the crown's skin."""
    t = cKDTree(centre); out = centre - np.c_[axis_xz[:, 0], centre[:, 1], axis_xz[:, 1]]; out /= np.maximum(np.linalg.norm(out, axis=1, keepdims=True), 0.2)
    dirn = 0.75 * out + np.array([0, 0.75, 0]); dirn /= np.linalg.norm(dirn, axis=1, keepdims=True)
    occ = np.zeros(len(centre))
    for i, nb in enumerate(t.query_ball_point(centre, 2.6)):
        nb = np.array(nb); v = centre[nb] - centre[i]; d = np.linalg.norm(v, axis=1); m = d > 1e-3
        if m.any(): occ[i] = (area[nb[m]] * np.maximum(0, (v[m] / d[m, None]) @ dirn[i]) ** 1.5 * np.exp(-d[m] / 1.3)).sum()
    a, b = np.percentile(occ, [8, 96]); x = np.clip((occ - a) / max(b - a, 1e-6), 0, 1)
    return 1.0 - (1.0 - lo) * x
