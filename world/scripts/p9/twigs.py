"""Recovers the twig prototypes of the Poly Haven conifers (Phase 9).

Their foliage is one merged mesh of millions of needles, written prototype copy after prototype copy.
Connected parts keep the file order, so the sequence of part sizes repeats for every copy; a rigid + scale
fit (Umeyama) then gives each copy's exact transform. Blocks that always follow each other with the same
relative transform are joined into one twig.
"""
import zlib
import numpy as np
from scipy.sparse import coo_matrix
from scipy.sparse.csgraph import connected_components


def islands(I, n):
    return connected_components(coo_matrix((np.ones(len(I) * 2, np.int8), (np.r_[I[:, 0], I[:, 1]], np.r_[I[:, 1], I[:, 2]])), (n, n)), False)


def fit(A, B):
    """B ~ s R A + t (Umeyama); returns s, R, t, rms residual."""
    ca, cb = A.mean(0), B.mean(0); X, Y = A - ca, B - cb
    U, S, Vt = np.linalg.svd(Y.T @ X / len(A)); d = np.sign(np.linalg.det(U @ Vt)); Dg = np.diag([1, 1, d])
    R = U @ Dg @ Vt; s = np.trace(np.diag(S) @ Dg) / max((X ** 2).sum(1).mean(), 1e-12); t = cb - s * R @ ca
    return s, R, t, np.sqrt((((s * (R @ A.T).T + t) - B) ** 2).sum(1).mean())


def blocks(m):
    """The foliage as [(signature, first triangle, last triangle)]: a run of stems and the needles after it."""
    I = m["I"]; _, l = islands(I, len(m["P"])); tl = l[I[:, 0]]
    st = np.r_[0, np.flatnonzero(np.diff(tl)) + 1]; seq = np.diff(np.r_[st, len(I)]); n = len(seq); st = np.r_[st, len(I)]
    big = seq > 40; starts = np.unique(np.r_[0, np.flatnonzero(big & ~np.r_[False, big[:-1]]), n])
    return [(seq[a:b], int(st[a]), st[a:b + 1]) for a, b in zip(starts[:-1], starts[1:])]


def sig(seq):
    return (zlib.crc32(np.asarray(seq, np.int64).tobytes()), len(seq))


class Twigs:
    """Prototypes shared by all variants of an asset. add(mesh) -> [(type, s, R, t)] for that variant."""
    def __init__(self):
        self.proto = {}          # signature -> corner arrays (P, N, UV) of the first copy seen
        self.split = {}          # signature of a mixed block -> island index to cut it at

    def _fit(self, m, key, f0, nf):
        c = m["P"][m["I"][f0:f0 + nf].ravel()].astype(np.float64)
        if key not in self.proto:
            self.proto[key] = dict(P=c, N=m["N"][m["I"][f0:f0 + nf].ravel()], UV=m["UV"][m["I"][f0:f0 + nf].ravel()])
        A = self.proto[key]["P"]; pick = np.linspace(0, len(A) - 1, min(240, len(A))).astype(int)
        return fit(A[pick], c[pick])

    def add(self, m):
        out, queue = [], [(s, sig(s), st) for s, _, st in blocks(m)][::-1]
        while queue:
            seq, key, st = queue.pop()
            if key in self.split:
                k = self.split[key]
                queue.append((seq[k:], sig(seq[k:]), st[k:])); queue.append((seq[:k], sig(seq[:k]), st[:k + 1])); continue
            s, R, t, e = self._fit(m, key, int(st[0]), int(st[-1] - st[0]))
            if e > 0.004 and len(seq) > 2:                    # two twigs in one block: find where the rigid fit breaks
                A = self.proto[key]["P"]; c = m["P"][m["I"][st[0]:st[-1]].ravel()].astype(np.float64); o = (st - st[0]) * 3
                lo, hi = 1, len(seq) - 1
                while lo < hi:
                    k = (lo + hi + 1) // 2
                    if fit(A[:o[k]], c[:o[k]])[3] < 0.002: lo = k
                    else: hi = k - 1
                self.split[key] = lo; del self.proto[key]
                return None                                   # the caller starts over with the new cut
            out.append((key, s, R, t))
        return out


def recover(meshes):
    """-> (Twigs, [blocks per mesh])"""
    tw = Twigs()
    while True:
        out = []
        for m in meshes:
            r = tw.add(m)
            if r is None: break
            out.append(r)
        else:
            return tw, out


def join(variants, protos):
    """variants: lists of blocks (Twigs.add) -> twig types [[(key, s, R, t) relative to the first block]...] and per variant [(type, s, R, t)]."""
    rel = {}
    inv = lambda a, b: (b[1] / a[1], a[2].T @ b[2], a[2].T @ (b[3] - a[3]) / a[1])
    for v in variants:
        for a, b in zip(v[:-1], v[1:]):
            rel.setdefault((a[0], b[0]), []).append(inv(a, b))
    link = {}
    for (p, q), r in rel.items():
        T = np.array([x[2] for x in r]); md = np.median(T, 0); ok = np.linalg.norm(T - md, axis=1) < 0.01
        if ok.sum() > 8 and ok.mean() > 0.5: link[(p, q)] = md
    types, out = {}, []
    for v in variants:
        res, i = [], 0
        while i < len(v):
            j = i
            while j + 1 < len(v) and (v[j][0], v[j + 1][0]) in link and np.linalg.norm(inv(v[j], v[j + 1])[2] - link[(v[j][0], v[j + 1][0])]) < 0.01: j += 1
            key = tuple(x[0] for x in v[i:j + 1])
            if key not in types: types[key] = [(x[0],) + inv(v[i], x) for x in v[i:j + 1]]
            res.append((key,) + v[i][1:]); i = j + 1
        out.append(res)
    return types, out


def geometry(tp, protos):
    """Corner soup (P, N, UV) of a twig type in the frame of its first block."""
    P, N, UV = [], [], []
    for key, s, R, t in tp:
        g = protos[key]; P.append(s * (R @ g["P"].T).T + t); N.append((R @ g["N"].T).T); UV.append(g["UV"])
    return np.concatenate(P), np.concatenate(N), np.concatenate(UV)


if __name__ == "__main__":
    import sys
    from gltf_lite import Gltf
    for p in sys.argv[1:]:
        g = Gltf(p); tw, vs = recover([next(m for n, m in g.mesh(nd) if "twig" in n) for nd in g.g["nodes"] if "mesh" in nd])
        types, out = join(vs, tw.proto); print(p.split("/")[-1], "protos", len(tw.proto), "types", len(types), "splits", len(tw.split))
        for k, v in types.items():
            q = geometry(v, tw.proto)[0]; print("   blocks %2d tris %6d size %s copies %s" % (len(k), len(q) // 3, np.ptp(q, 0).round(2), [sum(x[0] == k for x in o) for o in out]))
