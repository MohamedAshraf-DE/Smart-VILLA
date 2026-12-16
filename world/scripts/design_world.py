"""Phase 8 world design: the mountain landform and the road, independent of any engine.

  py -3.12 -I world/scripts/design_world.py [--preview out.png]

Inputs (written by SmartVilla.exe --export-heights, the engine's own height function):
  world/export/base_near.f32  1 m grid around the route        world/export/base_far.f32  8 m grid to the horizon

Outputs (world/export/):
  centerline.json      the road, one sample per metre: position (OpenGL axes: +X east, +Y up,
                       +Z south), tangent, curvature, superelevation, crown, and per side the
                       cut/fill height, retaining wall, ditch and guardrail flags; markings;
                       the turnaround plaza; the scenic opening
  terrain_near.f32     final heights (0.5 m grid) incl. cut and fill, + terrain_near_w.f32 (blend weight)
  terrain_far.f32      added relief (8 m grid): the mountains north of the estate
  (+ .json headers)    grid origin / size / step

Design rules (Japanese mountain road, design speed 40-50 km/h):
  * horizontal: a C2 parametric cubic spline through hand-placed waypoints (smooth curvature)
  * vertical: the terrain along the route low-passed (sigma 30 m), grades limited to 8.5 %,
    then rounded (vertical curves) - the road follows the land, so cut and fill stay modest
  * cross-section: 2 x 3.0 m lanes + 0.5 m paved strips = 7.0 m; 2 % crown on straights;
    superelevation e = min(7 %, 0.35 V^2 / 127 R) with a run-off over ~25 m
  * grading: cut slopes 1:0.8, retaining walls where the cut would exceed 3.5 m,
    fill slopes 1:1.5, a 0.5 m concrete U-ditch on the cut side, guardrails on fills > 1.2 m
    and on the outside of tight bends
"""
import json, math, os, re, sys
import numpy as np
from scipy import interpolate, ndimage, spatial

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
EXP = os.path.join(ROOT, "world", "export")

# ------------------------------------------------------------------------------ inputs
def load_grid(name):
    h = json.load(open(os.path.join(EXP, name + ".json")))
    a = np.fromfile(os.path.join(EXP, name), dtype=np.float32).reshape(h["nz"], h["nx"])
    return h, a

def grid_sampler(name):
    h, a = load_grid(name)
    xs = h["x0"] + np.arange(h["nx"]) * h["step"]
    zs = h["z0"] + np.arange(h["nz"]) * h["step"]
    spl = interpolate.RectBivariateSpline(zs, xs, a, kx=3, ky=3)
    return lambda x, z: spl.ev(z, x)

base_near = grid_sampler("base_near.f32")
base_far = grid_sampler("base_far.f32")

# ------------------------------------------------------------------------------ noise
def _grad_noise(x, z, seed):
    """2D gradient (Perlin) noise in [-1, 1], vectorised."""
    rng = np.random.RandomState(seed)
    perm = rng.permutation(256)
    perm = np.concatenate([perm, perm])
    ang = rng.rand(256) * 2 * np.pi
    gx, gz = np.cos(ang), np.sin(ang)
    xi, zi = np.floor(x).astype(np.int64), np.floor(z).astype(np.int64)
    xf, zf = x - xi, z - zi
    xi &= 255; zi &= 255
    def g(ix, iz, dx, dz):
        h = perm[perm[ix] + iz]
        return gx[h] * dx + gz[h] * dz
    u = xf * xf * xf * (xf * (xf * 6 - 15) + 10)
    v = zf * zf * zf * (zf * (zf * 6 - 15) + 10)
    n00 = g(xi, zi, xf, zf); n10 = g(xi + 1, zi, xf - 1, zf)
    n01 = g(xi, zi + 1, xf, zf - 1); n11 = g(xi + 1, zi + 1, xf - 1, zf - 1)
    return 1.414 * ((n00 * (1 - u) + n10 * u) * (1 - v) + (n01 * (1 - u) + n11 * u) * v)

def fbm(x, z, scale, octaves, seed, ridged=False):
    s, a, tot, norm = 1.0 / scale, 1.0, 0.0, 0.0
    for o in range(octaves):
        n = _grad_noise(x * s + 17.3 * o, z * s - 9.1 * o, seed + o)
        if ridged:
            n = 1.0 - np.abs(n); n = n * n
        tot = tot + a * n; norm += a
        s *= 2.03; a *= 0.5
    return tot / norm

def sstep(a, b, x):
    t = np.clip((x - a) / (b - a), 0.0, 1.0)
    return t * t * (3 - 2 * t)

# ------------------------------------------------------------------------------ landform
def relief(x, z):
    """Relief added to the engine's base landscape north of the estate (zero for z > -110)."""
    x = np.asarray(x, dtype=np.float64); z = np.asarray(z, dtype=np.float64)
    north = sstep(-110.0, -760.0, z)
    rise = 22.0 * north + 140.0 * sstep(-700.0, -1900.0, z)
    ridges = (fbm(x, z, 210.0, 4, 11, ridged=True) - 0.45) * 18.0 * sstep(-140.0, -560.0, z)
    hills = fbm(x, z, 420.0, 3, 23) * 12.0 * north
    # distant ranges: layered silhouettes, the highest furthest away
    far = 0.0
    for (cz, h, w, sc, sd) in ((-1500.0, 160.0, 420.0, 520.0, 31), (-2300.0, 300.0, 600.0, 760.0, 41), (-3300.0, 460.0, 800.0, 980.0, 53)):
        band = np.exp(-((z - cz) / w) ** 2)
        far = far + band * h * (0.55 + 0.45 * fbm(x, z, sc, 4, sd, ridged=True))
    # a valley opening to the south-west keeps a window to the sea from the upper road
    return rise + ridges + hills + far

# Phase 10: the bay. Past the old summit the road crosses an arm of water on a long low bridge. It lies in
# the mountains (an inlet's worth of water at 211 m, its far arm lost in the mist): the real sea is 230 m
# below, several kilometres of road away. Local axes: a along the bridge, b to its right (north).
BAY_C, BAY_U, BAY_Y = (-420.0, -1449.0), (-0.9532, -0.3023), 211.0
BAY_ISLES = [(-70.0, -62.0, 13.0), (84.0, 118.0, 24.0), (-30.0, 250.0, 34.0)]      # rocky islets with pines: a, b, radius


def bay_sdf(x, z):
    """Distance from the shoreline in metres, negative on the water (approximate, with coves and points)."""
    x = np.asarray(x, dtype=np.float64); z = np.asarray(z, dtype=np.float64)
    dx, dz = x - BAY_C[0], z - BAY_C[1]
    a = dx * BAY_U[0] + dz * BAY_U[1]
    b = -dx * BAY_U[1] + dz * BAY_U[0]
    r = 70.0
    qa = np.abs(a) - (188.0 + 0.22 * np.maximum(b, 0.0) - r)
    qb = np.abs(b - 235.0) - (383.0 - r)
    s = np.hypot(np.maximum(qa, 0), np.maximum(qb, 0)) + np.minimum(np.maximum(qa, qb), 0) - r
    s = s + fbm(x, z, 95.0, 3, 71) * 30.0 * sstep(20.0, 75.0, np.abs(b)) + fbm(x, z, 14.0, 2, 77) * 2.2
    for ia, ib, ir in BAY_ISLES:
        s = np.maximum(s, ir + fbm(x, z, 17.0, 2, 79) * 6.0 - np.hypot(a - ia, (b - ib) * 1.35))
    return s


def bay_box(x, z):
    """1 around the bay, where low ground means shore; 0 elsewhere (the hillside below the road is lower still)"""
    dx, dz = x - BAY_C[0], z - BAY_C[1]
    a, b = dx * BAY_U[0] + dz * BAY_U[1], -dx * BAY_U[1] + dz * BAY_U[0]
    return ((np.abs(a) < 235.0 + 0.22 * np.maximum(b, 0.0)) & (b > -195.0) & (b < 670.0)).astype(float)


def basin(x, z, h):
    """Carves the bay into the land h: floor, beach, slopes rising from it, and a wooded rim that keeps
    the water in where the hillside beyond falls away."""
    near = (np.abs(x - BAY_C[0]) < 700.0) & (np.abs(z - BAY_C[1] + 235.0) < 900.0)
    if not np.any(near):
        return h
    s = np.full(np.shape(h), 1e4); s[near] = bay_sdf(np.broadcast_to(x, np.shape(h))[near], np.broadcast_to(z, np.shape(h))[near])
    o = np.maximum(s, 0.0)
    up = BAY_Y + 0.15 + 0.11 * np.minimum(o, 12.0) + 0.55 * np.maximum(o - 12.0, 0.0)
    lo = BAY_Y + 0.15 + 0.09 * np.minimum(o, 12.0) + 0.32 * np.clip(o - 12.0, 0.0, 45.0) - 0.62 * np.maximum(o - 66.0, 0.0)
    floor = BAY_Y + 0.15 - np.minimum(np.maximum(-s, 0.0) * 0.24, 7.0)
    return np.where(s < 0.0, floor, np.maximum(np.minimum(h, up), lo))


CONFORM = None   # set in main(): the landform re-anchored to the road (see conform())


def scenic_valley(x, z, h):
    """The scenic opening: south of the ridge road's end the land falls away down a valley towards
    the coast, below the sight line from the plaza (the sea and the estate's headland in view)."""
    ox, oz = 205.0, -497.0
    dx, dz = -0.136, 0.991                           # down the valley, towards the sea (south-south-west)
    a = (x - ox) * dx + (z - oz) * dz
    b = -(x - ox) * dz + (z - oz) * dx
    width = 40.0 + 0.4 * np.maximum(a, 0.0)
    m = sstep(10.0, 38.0, a) * (1.0 - sstep(300.0, 380.0, a)) * np.exp(-(b / width) ** 2)
    target = np.maximum(36.0 - 0.17 * a, 3.0) + 0.12 * np.abs(b)
    return h + m * np.minimum(0.0, target - h)


def valley_w(x, z):
    a = (x - 205.0) * -0.136 + (z + 497.0) * 0.991
    b = -(x - 205.0) * 0.991 + (z + 497.0) * -0.136
    return sstep(10.0, 35.0, a) * np.exp(-(b / (40.0 + 0.4 * np.maximum(a, 0.0))) ** 2)


def raw_natural(x, z, valley=True):
    """The landform before the road: base landscape + relief (+ the scenic valley)."""
    x = np.asarray(x, dtype=np.float64); z = np.asarray(z, dtype=np.float64)
    far = base_far(np.clip(x, -2399, 2399), np.clip(z, -3999, -1))
    b = np.where((x > -119) & (x < 359) & (z > -759) & (z < -41), base_near(np.clip(x, -119, 359), np.clip(z, -759, -41)), far)
    # Phase 8.4: the switchbacks run along the near grid's north and east borders: blended there
    # over 24 m instead of the step (up to 1.6 m) between the two grids
    wn = np.minimum(sstep(-759.0, -735.0, z), sstep(359.0, 335.0, x))
    b = far + (b - far) * np.where((x > -119) & (z < -41), wn, 1.0)
    return scenic_valley(x, z, b + relief(x, z)) if valley else b + relief(x, z)


# Phase 8.4: a stream gully running down the hillside (north -> south) between the first and the
# third switchback legs: the second leg crosses it on a bridge (see bridge flags in main()).
GULLY = [(234.0, -958.0), (240.0, -932.0), (228.0, -905.0), (215.0, -881.0), (221.0, -858.0), (233.0, -835.0),
         (222.0, -811.0), (206.0, -792.0), (198.0, -774.0)]
GULLY_DEPTH, GULLY_HALF = 12.0, 30.0


def gully(x, z):
    """Depth (>= 0) of the stream gully at (x, z): a V with a rounded floor along GULLY,
    fading out at both ends."""
    x = np.asarray(x, dtype=np.float64); z = np.asarray(z, dtype=np.float64)
    best = np.full(np.shape(x), 1e9); tpos = np.zeros(np.shape(x))
    acc = 0.0
    total = sum(math.hypot(b[0] - a[0], b[1] - a[1]) for a, b in zip(GULLY[:-1], GULLY[1:]))
    for a, b in zip(GULLY[:-1], GULLY[1:]):
        ax, az = a; bx, bz = b
        dx, dz = bx - ax, bz - az
        ll = dx * dx + dz * dz
        t = np.clip(((x - ax) * dx + (z - az) * dz) / ll, 0.0, 1.0)
        d = np.hypot(x - (ax + dx * t), z - (az + dz * t))
        better = d < best
        best = np.where(better, d, best)
        tpos = np.where(better, (acc + t * math.sqrt(ll)) / total, tpos)
        acc += math.sqrt(ll)
    prof = np.clip(1.0 - best / GULLY_HALF, 0.0, 1.0)
    prof = 0.88 * prof ** 1.5 + 0.12 * np.clip(1.0 - best / 3.0, 0.0, 1.0)    # the slopes, then the stream bed
    ends = sstep(0.0, 0.18, tpos) * sstep(1.0, 0.82, tpos)
    return GULLY_DEPTH * prof * ends


def natural(x, z):
    """natural_conformed() minus the stream gully; evaluated in blocks (the neighbour query keeps
    40 distances per point: a 5 M point grid at once would need several GB)."""
    x = np.asarray(x, dtype=np.float64); z = np.asarray(z, dtype=np.float64)
    shp = np.broadcast(x, z).shape
    xf = np.broadcast_to(x, shp).ravel(); zf = np.broadcast_to(z, shp).ravel()
    out = np.empty(xf.shape)
    B_ = 150000
    for a in range(0, len(xf), B_):
        xb, zb = xf[a:a + B_], zf[a:a + B_]
        # far from any road the conforming weights are zero: the raw land as it is (much faster)
        far_ = np.ones(len(xb), bool) if CONFORM is None else CONFORM[0].query(np.c_[xb, zb], distance_upper_bound=175.0)[0] > 170.0
        hb = np.empty(len(xb))
        if far_.any(): hb[far_] = raw_natural(xb[far_], zb[far_])
        if (~far_).any(): hb[~far_] = natural_conformed(xb[~far_], zb[~far_])
        out[a:a + B_] = basin(xb, zb, hb - gully(xb, zb))
    return out.reshape(shp)


def taper(d):
    """Weights fade to 0 at the k-th neighbour's distance (per point, a continuous function of
    position): when the neighbour set changes, the outgoing sample's weight is already 0, so
    the weighted fields have no seams."""
    dk = d[:, -1:]
    t = np.clip((dk - d) / (0.3 * dk + 1e-6), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def natural_conformed(x, z):
    """Terrain before the road is cut in. Near the route the landform is re-anchored to the
    road's height (a road follows the land; here the land is authored to follow the road):
      N = Y(x,z) + 0.6 (Nraw - Nroute(x,z)) + 0.42 (Zroute - z)   within ~30 m, back to Nraw by ~110 m
    (the last term is an authored hillside rising to the north: cuts and walls uphill, open
    views over guardrails downhill towards the sea)
    Y and Nroute are Gaussian-weighted averages (sigma 30 m) of the road height and of Nraw
    over route samples every 4 m: smooth between the legs of a hairpin."""
    raw = raw_natural(x, z)
    if CONFORM is None:
        return raw
    tree, ys, ns, zs, ext = CONFORM
    shp = np.shape(raw)
    P = np.c_[np.ravel(x), np.ravel(z)]
    d, k = tree.query(P, k=40)
    w = np.exp(-(d / 30.0) ** 2) * taper(d) + 1e-12
    Y = (w * ys[k]).sum(1) / w.sum(1)
    Nr = (w * ns[k]).sum(1) / w.sum(1)
    raw_f = np.ravel(raw)
    Zw = (w * zs[k]).sum(1) / w.sum(1)
    hill = 0.42 * np.clip(Zw - P[:, 1], -40.0, 60.0)          # the hillside rises to the north
    conf = Y + 0.6 * (raw_f - Nr) + hill
    # Phase 8.4: the switchback hillside. Around legs that lie one above the other, the terms
    # above made a ridge and a trough between every pair (the hill term flips where the nearest
    # leg changes). There the land is a weighted plane fitted to the road heights around the
    # point (sigma 48 m, 16 m samples) - one even slope from leg to leg - with its slopes drawn
    # towards the authored hillside (0, rising 0.42 to the north) where the road alone does not
    # fix them (beside a single leg, beyond the last one).
    etree, ex, ez, ey, en, es = ext
    d2, k2 = etree.query(P, k=min(200, len(ex)))   # 16 m samples: both legs on either side of any point
    w2 = np.exp(-(d2 / 48.0) ** 2) * taper(d2) + 1e-12
    dx = ex[k2] - P[:, :1]; dz = ez[k2] - P[:, 1:]
    sw = w2.sum(1)
    lam = 900.0 * sw
    A = np.empty((len(P), 3, 3)); b = np.empty((len(P), 3))
    A[:, 0, 0] = sw;                    A[:, 0, 1] = (w2 * dx).sum(1);            A[:, 0, 2] = (w2 * dz).sum(1)
    A[:, 1, 1] = (w2 * dx * dx).sum(1) + lam; A[:, 1, 2] = (w2 * dx * dz).sum(1); A[:, 2, 2] = (w2 * dz * dz).sum(1) + lam
    A[:, 1, 0] = A[:, 0, 1]; A[:, 2, 0] = A[:, 0, 2]; A[:, 2, 1] = A[:, 1, 2]
    b[:, 0] = (w2 * ey[k2]).sum(1); b[:, 1] = (w2 * dx * ey[k2]).sum(1); b[:, 2] = (w2 * dz * ey[k2]).sum(1) + lam * (-0.42)
    plane = np.linalg.solve(A, b[..., None])[:, 0, 0]
    # local relief of the raw land (minus its mean over ~35 m): the raw land's own rise to the
    # north is already in the plane and must not be counted twice
    ring = np.zeros_like(raw_f)
    for rr_, na in ((17.0, 8), (35.0, 16)):
        for a in range(na):
            an = 2.0 * math.pi * (a + 0.5 * (rr_ > 20)) / na
            ring += raw_natural(P[:, 0] + rr_ * math.cos(an), P[:, 1] + rr_ * math.sin(an))
    relief = raw_f - ring / 24.0
    conf2 = plane + 0.7 * relief
    se = (w2 * es[k2]).sum(1) / sw                      # 1 where the nearby road is the extension
    conf = conf + (conf2 - conf) * se
    wc_ext = 1.0 - sstep(45.0, 150.0, d2[:, 0])
    wc = (1.0 - sstep(30.0, 110.0, d[:, 0])) * sstep(-62.0, -105.0, P[:, 1])   # the plateau at the gate stays as it is
    wc = wc + (wc_ext - wc) * se
    conf = np.where(conf > raw_f, raw_f + (conf - raw_f) * (1.0 - 0.85 * valley_w(P[:, 0], P[:, 1])), conf)   # keep the valley open
    return (raw_f + (conf - raw_f) * wc).reshape(shp)

# ------------------------------------------------------------------------------ route
# Waypoints (x, z) leaving the estate's loop road at the gate, heading north into the hills.
#   start straight - forest entrance - long right sweeper - left hairpin + right bend (the S)
#   - climbing right-hander - the ridge road along the scenic opening - turnaround plaza
WAYPOINTS = [
    (13.55, -55.0), (13.55, -66.0), (13.2, -90.0), (14.5, -118.0),                       # straight, forest entrance
    (24.0, -160.0), (48.0, -205.0), (88.0, -238.0), (135.0, -258.0),                   # long right sweeper
    (174.0, -280.0), (194.0, -316.0), (186.0, -356.0), (156.0, -381.0), (118.0, -393.0),   # left hairpin
    (92.0, -410.0), (82.0, -440.0), (90.0, -472.0),                                     # right bend (S)
    (112.0, -496.0), (146.0, -508.0), (184.0, -510.0), (214.0, -506.0),                 # ridge road, scenic opening
    # Phase 8.4: the road continues past the scenic lay-by (the old plaza) and climbs the hillside
    # in five long switchback legs to the summit turnaround
    (245.0, -503.0), (280.0, -512.0), (318.0, -535.0), (350.0, -570.0), (372.0, -615.0), (378.0, -665.0),
    (362.0, -708.0), (315.0, -732.0), (240.0, -742.0), (150.0, -746.0), (60.0, -750.0), (-30.0, -756.0), (-95.0, -768.0),   # leg A (west)
    (-135.0, -792.0), (-140.0, -822.0), (-115.0, -842.0),                                                                   # hairpin 1
    (-50.0, -850.0), (40.0, -852.0), (130.0, -855.0), (220.0, -858.0), (310.0, -864.0), (400.0, -872.0), (490.0, -880.0), (550.0, -892.0),   # leg B (east), the bridge
    (590.0, -915.0), (598.0, -948.0), (575.0, -972.0),                                                                      # hairpin 2
    (510.0, -982.0), (420.0, -986.0), (330.0, -990.0), (240.0, -996.0), (150.0, -1002.0), (60.0, -1008.0), (-30.0, -1016.0), (-90.0, -1030.0),   # leg C (west), the rock shed
    (-125.0, -1055.0), (-122.0, -1086.0), (-95.0, -1104.0),                                                                 # hairpin 3
    (-30.0, -1110.0), (60.0, -1112.0), (150.0, -1116.0), (240.0, -1122.0), (330.0, -1130.0), (420.0, -1142.0), (490.0, -1160.0),   # leg D (east)
    (540.0, -1170.0), (575.0, -1186.0), (590.0, -1210.0), (574.0, -1233.0), (536.0, -1242.0),                                # hairpin 4
    (470.0, -1244.0), (390.0, -1245.0), (300.0, -1247.0), (210.0, -1250.0), (130.0, -1253.0),                               # leg E (west) to the summit
]
# the scenic lay-by where the first section used to end: beside the ridge road on the valley side
LAYBY_AT = (226.0, -505.0)
LAYBY_LEN, LAYBY_W, LAYBY_R = 42.0, 8.5, 6.0
# Phase 10: on from the old summit plaza: down to the bay, across it, and into the woods on the other side.
# A separate curve joined at the last sample, so every station before it stays where it was.
BEYOND = [(80.0, -1256.0), (30.0, -1265.0), (-20.0, -1284.0), (-66.0, -1313.0), (-112.0, -1341.0), (-162.0, -1363.5),
          (-215.0, -1383.9), (-318.0, -1416.6), (-420.0, -1449.0), (-522.0, -1481.4), (-625.0, -1514.0),                # the bridge
          (-668.0, -1525.0), (-712.0, -1523.0), (-752.0, -1502.0), (-786.0, -1470.0), (-826.0, -1449.0), (-872.0, -1453.0),
          (-908.0, -1482.0), (-942.0, -1516.0), (-986.0, -1535.0), (-1034.0, -1530.0), (-1080.0, -1511.0)]
BRIDGE_Y = 217.0
# houses beside the road: station past the old summit, side (+1 left), model, length and width of the level yard
HOUSES = [(26.0, -1, "house_a", 12.0, 8.5), (935.0, 1, "house_b", 11.0, 7.5), (990.0, -1, "house_a", 11.0, 7.5), (1112.0, 1, "house_c", 11.0, 7.5)]
EXT_S0 = 760.0      # station where the extension's steady climb takes over (past the lay-by)


def curvature(x, z):
    dx, dz = np.gradient(x), np.gradient(z)
    ddx, ddz = np.gradient(dx), np.gradient(dz)
    return (dx * ddz - dz * ddx) / np.maximum(np.hypot(dx, dz), 1e-9) ** 3 / 1.0
JUNCTION = (13.55, -49.5)       # outer edge of the estate loop road (surface y = 0.0)
HALF = 3.5                      # paved half width
SHOULDER = 0.8                  # unpaved shoulder beyond the paved edge
DITCH_W = 0.5                   # U-ditch (cut side)
CUT_SLOPE, FILL_SLOPE = 1.0 / 0.8, 1.0 / 1.5
WALL_TRIGGER, WALL_MAX = 3.5, 5.0
UNDER = 0.06                    # terrain under the asphalt (hidden)
DS = 1.0
PLAZA_LEN, PLAZA_HALFW, PLAZA_R = 34.0, 12.0, 6.0


def build_route():
    w = np.array(WAYPOINTS, dtype=np.float64)
    d = np.r_[0, np.cumsum(np.hypot(*np.diff(w, axis=0).T))]
    tck, _ = interpolate.splprep([w[:, 0], w[:, 1]], u=d / d[-1], k=3, s=2.0)
    u = np.linspace(0, 1, 20000)
    x, z = interpolate.splev(u, tck)
    seg = np.hypot(np.diff(x), np.diff(z))
    s = np.r_[0, np.cumsum(seg)]
    L = s[-1]
    st = np.arange(0.0, L, DS)
    ui = np.interp(st, s, u)
    x, z = interpolate.splev(ui, tck)
    dx, dz = interpolate.splev(ui, tck, der=1)
    ddx, ddz = interpolate.splev(ui, tck, der=2)
    sp = np.hypot(dx, dz)
    tx, tz = dx / sp, dz / sp
    kappa = (dx * ddz - dz * ddx) / sp ** 3     # > 0: turning towards +z x +x ... sign fixed below
    return st, np.asarray(x), np.asarray(z), tx, tz, kappa


def beyond(st, x, z, tx, tz, kappa, y):
    """The old route + BEYOND. Returns the joined arrays (1 m samples) and the old length."""
    p = np.array([(x[-1], z[-1])] + BEYOND)
    d = np.r_[0, np.cumsum(np.hypot(*np.diff(p, axis=0).T))]
    cs = interpolate.CubicSpline(d, p, bc_type=((1, (tx[-1], tz[-1])), (2, (0.0, 0.0))))
    u = np.linspace(0, d[-1], 30000)
    q = cs(u)
    arc = np.r_[0, np.cumsum(np.hypot(*np.diff(q, axis=0).T))]
    sn = np.arange(1.0, arc[-1], DS)
    ui = np.interp(sn, arc, u)
    (nx_, nz_), (d1x, d1z), (d2x, d2z) = cs(ui).T, cs(ui, 1).T, cs(ui, 2).T
    sp = np.hypot(d1x, d1z)
    kn = (d1x * d2z - d1z * d2x) / sp ** 3
    # heights: level off the summit, the bridge dead level, then gently up through the woods
    over = (np.abs((nx_ - BAY_C[0]) * BAY_U[0] + (nz_ - BAY_C[1]) * BAY_U[1]) < 222.0)
    b0, b1 = sn[over][0], sn[over][-1]
    kx = [0.0, 40.0, b0 * 0.55, b0 - 15.0, b1 + 15.0, b1 + 90.0, b1 + 230.0, b1 + 350.0, b1 + 430.0, sn[-1]]
    ky = [y[-1], y[-1], 218.0, BRIDGE_Y, BRIDGE_Y, 218.2, 224.0, 227.2, 227.6, 227.6]
    yn = interpolate.PchipInterpolator(kx, ky)(sn)
    j = len(st)
    yy = np.r_[y, yn]
    ys_ = ndimage.gaussian_filter1d(yy, 7.0 / DS, mode="nearest")
    w = sstep(st[-1] - 2.0, st[-1] + 25.0, np.r_[st, st[-1] + sn]) * (1 - sstep(st[-1] + sn[-1] - 30, st[-1] + sn[-1] - 12, np.r_[st, st[-1] + sn]))
    yy = yy + (ys_ - yy) * w
    return (np.r_[st, st[-1] + sn], np.r_[x, nx_], np.r_[z, nz_], np.r_[tx, d1x / sp], np.r_[tz, d1z / sp], np.r_[kappa, kn], yy, j)


def profile(st, x, z):
    n = raw_natural(x, z, valley=False)   # the road's grade line ignores the scenic valley below it
    y = ndimage.gaussian_filter1d(n, 30.0 / DS, mode="nearest")
    y = y + (0.0 - y[0]) * np.exp(-st / 60.0)          # meet the loop road at y = 0
    y[st < 6] = 0.0
    g = 0.085
    for _ in range(200):                                 # grade limit, both directions
        for i in range(1, len(y)):
            y[i] = np.clip(y[i], y[i - 1] - g * DS, y[i - 1] + g * DS)
        for i in range(len(y) - 2, -1, -1):
            y[i] = np.clip(y[i], y[i + 1] - g * DS, y[i + 1] + g * DS)
        y[st < 6] = 0.0
    y = ndimage.gaussian_filter1d(y, 8.0 / DS, mode="nearest")   # vertical curves
    y[st < 4] = 0.0
    # Phase 8.4: the switchbacks climb all the way (a mountain pass road does not dip on every
    # leg): from EXT_S0 a steady grade, eased to 55 % of it through the hairpins (their inner
    # edge is steeper), to a summit height that follows the land
    i0 = int(np.searchsorted(st, EXT_S0))
    if i0 < len(st) - 10:
        kap = np.abs(ndimage.gaussian_filter1d(curvature(x, z), 6.0 / DS, mode="nearest"))
        f = 1.0 - 0.45 * sstep(1.0 / 90.0, 1.0 / 35.0, kap)
        f = ndimage.gaussian_filter1d(f, 25.0 / DS, mode="nearest")
        yS = float(ndimage.gaussian_filter1d(n, 30.0 / DS, mode="nearest")[-1]) - 6.0
        rise = yS - y[i0]
        cum = np.cumsum(f[i0:]) * DS
        g_avg = rise / cum[-1]
        g_avg = min(g_avg, 0.072 / f[i0:].max())
        yext = y[i0] + g_avg * (cum - cum[0])
        blend = sstep(EXT_S0, EXT_S0 + 80.0, st[i0:])
        y[i0:] = y[i0:] + (yext - y[i0:]) * blend
    # level into the plaza: the last 8 m are flat at the plaza's height (the plaza takes over
    # 3 m before MRoadGen's end cap, so there is no step where the road hands over)
    L = st[-1]
    yE = y[-1]
    i8 = int(np.searchsorted(st, L - 8.0))
    y = y + (yE - y[i8]) * np.clip((st - (L - 80.0)) / 72.0, 0.0, 1.0)   # the extra rise, spread evenly
    y[i8:] = yE
    ys = ndimage.gaussian_filter1d(y, 5.0 / DS, mode="nearest")             # vertical curve into the level
    y = np.where(st > L - 60.0, ys, y)
    y[-1] = yE
    return y, n


def cross_section(kappa, st):
    R = 1.0 / np.maximum(np.abs(kappa), 1e-6)
    V = 50.0
    e = np.minimum(0.07, 0.35 * V * V / (127.0 * R))
    e = np.where(R > 400, 0.0, e)
    # bank towards the centre of curvature: left side lower when turning left. Phase 9: the signed
    # bank is smoothed as a whole. Smoothing only its size left a step of up to 0.2 m at the road's
    # edges where one bend turns into the next (s = 450): a jolt for the car and a kink in the lines.
    turn_left = np.sign(ndimage.gaussian_filter1d(kappa, 3.0 / DS, mode="nearest"))
    signed = ndimage.gaussian_filter1d(turn_left * e, 10.0 / DS, mode="nearest")
    e = np.abs(signed)
    crown = 0.02 * (1.0 - np.clip(e / 0.02, 0.0, 1.0))
    bank_left = -signed              # dz/dlat for lat along the left vector
    bank_left[st < 15] = 0.0
    crown[st < 15] = 0.0             # the junction stays flat (meets the level loop road)
    ramp = np.clip((st - 8.0) / 7.0, 0.0, 1.0)
    flat_end = 1.0 - sstep(st[-1] - 30.0, st[-1] - 6.0, st)   # level cross-section where the flat plaza takes over
    return bank_left * flat_end, crown * ramp * flat_end + 0.0, e


def surface_y(yc, bank_left, crown, lat):
    lat_c = np.clip(lat, -HALF, HALF)
    return yc + bank_left * lat_c - crown * np.abs(lat_c)


# ------------------------------------------------------------------------------ grading
def grade(cl, plaza):
    step = 0.5
    jn = cl["joint"]                                   # the old grid's origin, continued in whole steps to the new corner
    ox0, oz0 = cl["x"][:jn].min() - 135.0, cl["z"][:jn].min() - 135.0
    x0 = ox0 - step * math.ceil(max(0.0, ox0 - (cl["x"].min() - 135.0)) / step)
    z0 = oz0 - step * math.ceil(max(0.0, oz0 - (cl["z"].min() - 135.0)) / step)
    x1, z1 = cl["x"].max() + 135.0, -44.0
    nx, nz = int((x1 - x0) / step) + 1, int((z1 - z0) / step) + 1
    gx = x0 + np.arange(nx) * step
    gz = z0 + np.arange(nz) * step
    X, Z = np.meshgrid(gx, gz)
    # the landform takes ten minutes to evaluate: kept while the route and the code above are unchanged
    import hashlib
    key = hashlib.md5(re.sub(r"(?m)^HOUSES = .*$", "", open(__file__, encoding="utf-8").read().split("# grading")[0].split("def cross_section")[0]).encode()
                      + np.round(np.c_[cl["x"], cl["y"], cl["z"]], 4).tobytes() + repr((x0, z0, nx, nz)).encode()).hexdigest()[:12]
    cache = os.path.join(EXP, "natural_cache.npz")
    old = np.load(cache) if os.path.exists(cache) else None
    old_nx, old_nz = int((x1 - ox0) / step) + 1, int((z1 - oz0) / step) + 1
    if old is not None and str(old["key"]) == key:
        N = old["N"].astype(np.float64)
    else:
        N = np.full(X.shape, np.nan)
        base = os.path.join(EXP, "natural_cache_first.npz")       # the first 4.3 km (same grid, same road): reused away from the new road
        if os.path.exists(base):
            A = np.load(base)["N"]
            assert A.shape == (old_nz, old_nx), (A.shape, old_nz, old_nx)
            N[nz - old_nz:, nx - old_nx:] = A
        near_new = spatial.cKDTree(np.c_[cl["x"][jn:], cl["z"][jn:]]).query(np.c_[X.ravel(), Z.ravel()], distance_upper_bound=200.0)[0].reshape(X.shape) < 190.0
        todo = np.isnan(N) | near_new | ((np.abs(X - BAY_C[0]) < 700.0) & (Z < -1150.0))
        print("landform: %.1f M of %.1f M points to evaluate" % (todo.sum() / 1e6, todo.size / 1e6), flush=True)
        N[todo] = natural(X[todo], Z[todo])
        np.savez(cache, key=key, N=N.astype(np.float32))
    H = N.copy()
    pts = np.c_[X.ravel(), Z.ravel()]
    lx, lz = cl["tz"], -cl["tx"]                      # left vector (t x up)
    e_out = HALF + SHOULDER
    n = len(cl["s"])
    cut_env = np.full(N.shape, np.inf); fill_env = np.full(N.shape, -np.inf)
    road_d = np.full(N.shape, np.inf); road_val = np.zeros(N.shape)
    chunk = 40
    for c0 in range(0, n, chunk):
        idx = np.arange(c0, min(n, c0 + chunk + 1))
        cx, cz = cl["x"][idx], cl["z"][idx]
        m = 60.0
        sel = (X >= cx.min() - m) & (X <= cx.max() + m) & (Z >= cz.min() - m) & (Z <= cz.max() + m)
        P = np.c_[X[sel], Z[sel]]
        tree = spatial.cKDTree(np.c_[cx, cz])
        r, k = tree.query(P)
        i = idx[k]
        off = P - np.c_[cl["x"][i], cl["z"][i]]
        lat = off[:, 0] * lx[i] + off[:, 1] * lz[i]
        side = np.where(lat >= 0, 0, 1)            # 0 left, 1 right
        edge_lat = np.where(lat >= 0, HALF, -HALF)
        ey = surface_y(cl["y"][i], cl["bank_left"][i], cl["crown"][i], edge_lat)
        sh_y = ey - 0.04 * SHOULDER                # the shoulder falls away at 4 %
        wall = cl["wall"][i, side]
        ditch = cl["ditch"][i, side]
        d = np.abs(lat) if True else r
        rr = np.maximum(r, d)                       # radial beyond the road ends
        beyond = np.maximum(rr - e_out, 0.0)
        # cut: walls are vertical (to wall_h) and then slope back
        wall_h = cl["wall_h"][i, side]
        # the step in the 0.5 m height grid happens 0.9-1.6 m behind the wall face, under the wall's
        # top (build_world_blender.py), so from the road the face is concrete, not stretched soil
        cut = np.where(wall, sh_y + np.clip((beyond - 0.9) / 0.7, 0.0, 1.0) * wall_h + np.maximum(beyond - 1.6, 0) * 1.0,
                       sh_y + beyond * CUT_SLOPE)
        # Phase 9: the 0.5 m grid filled the U-ditch and left its outer wall floating in the slope.
        # The ground now stays below the channel and below the concrete apron behind it.
        cut = np.where(ditch & (beyond < 0.55), ey - 0.50, np.where(ditch & ~wall, sh_y + np.maximum(beyond - 0.55, 0) * CUT_SLOPE, cut))
        fill = sh_y - beyond * FILL_SLOPE
        # Phase 8.4: on the bridge the gully stays open under the deck: no embankment, no ground
        # under the road, and the ground kept at least 1.4 m under the deck where it rises
        isb = cl["bridge"][i]
        cut = np.where(isb, np.minimum(cut, sh_y - 1.4 + np.maximum(beyond - 1.0, 0.0) * CUT_SLOPE), cut)
        fill = np.where(isb, -np.inf, fill)
        cut_env[sel] = np.minimum(cut_env[sel], cut)
        fill_env[sel] = np.maximum(fill_env[sel], fill)
        # under the road / shoulder / ditch (nearest sample)
        inside = rr <= e_out
        under = np.where(np.abs(lat) <= HALF, surface_y(cl["y"][i], cl["bank_left"][i], cl["crown"][i], lat) - UNDER,
                         ey - 0.04 * (np.abs(lat) - HALF) - 0.02)
        under = np.where(ditch & (np.abs(lat) > HALF - 0.45), ey - 0.50, under)      # from under the asphalt: the grid is as coarse as the ditch is wide
        cur_d = road_d[sel]; cur_v = road_val[sel]
        better = inside & (rr < cur_d) & ~isb
        cur_d = np.where(better, rr, cur_d); cur_v = np.where(better, under, cur_v)
        road_d[sel] = cur_d; road_val[sel] = cur_v
    # plaza (rounded rectangle at the end of the road)
    px, pz, pux, puz, py = plaza["cx"], plaza["cz"], plaza["ux"], plaza["uz"], plaza["y"]
    qa = (X - px) * pux + (Z - pz) * puz
    qb = -(X - px) * puz + (Z - pz) * pux
    # rounded far corners; square where the road comes in, 3 m back over MRoadGen's end cap
    # (build_world_blender.py cuts the road there and the plaza takes over)
    pr = np.where(qa > 0, PLAZA_R, 0.0)
    ax = np.abs(qa) - (np.where(qa > 0, PLAZA_LEN / 2, PLAZA_LEN / 2 + 3.0) - pr)
    bz = np.abs(qb) - (PLAZA_HALFW - pr)
    sdf = np.hypot(np.maximum(ax, 0), np.maximum(bz, 0)) + np.minimum(np.maximum(ax, bz), 0) - pr
    beyond = np.maximum(sdf - SHOULDER, 0.0)
    north_side = qb * plaza.get("hill", -1) > 0     # hill side (cut) gets a wall
    cut_env = np.minimum(cut_env, np.where(north_side, py - 0.03 + np.clip((beyond - 0.25) / 0.5, 0.0, 1.0) * 3.2 + np.maximum(beyond - 1.7, 0), py - 0.03 + beyond * CUT_SLOPE))
    fill_env = np.maximum(fill_env, py - 0.03 - beyond * FILL_SLOPE)
    inside_p = sdf <= SHOULDER
    road_val = np.where(inside_p & (sdf < road_d - e_out), np.where(sdf <= 0, py - UNDER, py - 0.03 - 0.04 * sdf), road_val)
    road_d = np.where(inside_p, np.minimum(road_d, 0.0), road_d)
    # Phase 8.4: lay-bys beside the road (rounded rectangles; the inner edge tucks 0.6 m under the
    # asphalt). The surface follows the road edge along the pad, 12 mm under it.
    for pad in cl.get("pads", []):
        qa = (X - pad["cx"]) * pad["ux"] + (Z - pad["cz"]) * pad["uz"]
        qb = -(X - pad["cx"]) * pad["uz"] + (Z - pad["cz"]) * pad["ux"]
        hl, hw, pr = pad["half_length"], pad["half_width"], pad["radius"]
        ax = np.abs(qa) - (hl - pr)
        bz = np.abs(qb) - (hw - pr)
        sdf = np.hypot(np.maximum(ax, 0), np.maximum(bz, 0)) + np.minimum(np.maximum(ax, bz), 0) - pr
        ypad = np.interp(pad["s"] + qa, pad["edge_s"], pad["edge_y"]) - 0.012
        beyond = np.maximum(sdf - SHOULDER, 0.0)
        cut_env = np.minimum(cut_env, ypad - 0.03 + beyond * CUT_SLOPE)
        fill_env = np.maximum(fill_env, ypad - 0.03 - beyond * FILL_SLOPE)
        inside_p = sdf <= SHOULDER
        road_val = np.where(inside_p & (sdf < road_d - e_out), np.where(sdf <= 0, ypad - UNDER, ypad - 0.03 - 0.04 * sdf), road_val)
        road_d = np.where(inside_p & (sdf <= 0), np.minimum(road_d, 0.0), road_d)
    H = np.minimum(H, cut_env)
    H = np.maximum(H, fill_env)
    # soften the creases where the slopes meet the land (not under the road)
    Hs = ndimage.gaussian_filter(H, 1.2)
    far_from_road = np.clip((road_d - (e_out + 1.0)) / 3.0, 0.0, 1.0)
    H = H + (Hs - H) * far_from_road
    # Phase 9: weathered relief. The slopes were as smooth as the splines they came from; water cuts
    # gullies down them (ridged noise stretched along the fall line, deeper where it is steeper) and
    # leaves hummocks between. Nothing changes within 2 m of the shoulder, the walls or the ditches.
    rng = np.random.default_rng(9)
    rng2 = np.random.default_rng(10)

    def fld(s_):
        # the first section keeps the noise it was planted on; the rest of the grid gets its own
        f = rng2.standard_normal(H.shape, dtype=np.float32)
        f[nz - old_nz:, nx - old_nx:] = rng.standard_normal((old_nz, old_nx)).astype(np.float32)
        f = ndimage.gaussian_filter(f, s_ / step)
        return f / f[nz - old_nz:, nx - old_nx:].std()
    Hb = ndimage.gaussian_filter(H, 5.0 / step)
    gzb, gxb = np.gradient(Hb, step)
    steep = np.hypot(gxb, gzb)
    warp = fld(9.0) * 2.2
    gully_n = 1.0 - np.minimum(np.abs(fld(4.2) + 0.25 * warp), 1.6) / 1.6            # 1 in the bed of a gully
    rill = 1.0 - np.minimum(np.abs(fld(1.5)), 1.5) / 1.5
    amp = np.clip((road_d - (e_out + 2.0)) / 9.0, 0.0, 1.0) ** 1.3 * np.clip(steep * 1.7, 0.12, 1.0)
    # ... nor at the estate's loop road and gate (not part of this route) or beside the lay-by and the plaza
    amp *= np.maximum(sstep(BAY_Y + 0.4, BAY_Y + 3.0, H), 1.0 - bay_box(X, Z))     # the beach and the bed of the bay stay smooth
    amp *= sstep(-66.0, -100.0, Z) * np.clip((ndimage.distance_transform_edt(road_d > 0.01) * step - 2.0) / 9.0, 0.0, 1.0) ** 1.3
    relief = -1.25 * gully_n ** 2.2 + 0.40 * fld(6.5) - 0.28 * rill ** 2 + 0.10 * fld(1.1)
    H = H + amp * (relief + 0.45)
    H = np.where(np.isfinite(road_d), np.where(road_d <= e_out, road_val, H), H)
    H = np.where(road_d <= 0.0, road_val, H)
    # weight: 1 inside, fading over the outer 20 m of the grid (there H == natural anyway)
    w = np.minimum.reduce([sstep(x0, x0 + 20, X), sstep(x1, x1 - 20, X), sstep(z0, z0 + 20, Z), np.ones_like(X)])
    w = np.where(Z > -50.0, np.maximum(w, 0.0) * sstep(-44.0, -50.0, Z), w)
    return dict(x0=x0, z0=z0, nx=nx, nz=nz, step=step), H.astype(np.float32), w.astype(np.float32), N


# Region of the engine's mountain terrain mesh (MountainWorld.cpp) and of the forest scatter:
# 24 m cells (aligned to the 1.2 / 4 / 24 m grids of the engine's terrain rings, which skip the
# cells), the first section's rectangle plus every cell within 165 m of the road north of
# z = -456 that lies inside the graded grid.
REGION_CELL = 24.0
REGION_OLD = (-120.0, 336.0, -624.0, -48.0)


def write_region(x, z, hdr):
    C_ = REGION_CELL
    gx0, gz0 = hdr["x0"], hdr["z0"]
    gx1, gz1 = gx0 + (hdr["nx"] - 1) * hdr["step"], gz0 + (hdr["nz"] - 1) * hdr["step"]
    rx0 = math.ceil((gx0 + 4.0) / C_) * C_
    rz0 = math.ceil((gz0 + 4.0) / C_) * C_
    rx1 = max(math.floor((gx1 - 4.0) / C_) * C_, REGION_OLD[1])
    rz1 = REGION_OLD[3]
    nx, nz = int(round((rx1 - rx0) / C_)), int(round((rz1 - rz0) / C_))
    tree = spatial.cKDTree(np.c_[x, z])
    cx = rx0 + (np.arange(nx) + 0.5) * C_
    cz = rz0 + (np.arange(nz) + 0.5) * C_
    CX, CZ = np.meshgrid(cx, cz)
    d, _ = tree.query(np.c_[CX.ravel(), CZ.ravel()])
    d = d.reshape(CX.shape)
    old = (CX > REGION_OLD[0]) & (CX < REGION_OLD[1]) & (CZ > REGION_OLD[2]) & (CZ < REGION_OLD[3])
    inside = (CX - C_ / 2 >= gx0 + 4.0) & (CX + C_ / 2 <= gx1 - 4.0) & (CZ - C_ / 2 >= gz0 + 4.0)
    d = np.where((bay_sdf(CX, CZ) < 45.0) & (d < 260.0), 100.0, d)                   # the shores around the bridge
    m = old | ((d < 165.0) & (CZ + C_ / 2 <= -456.0) & inside)
    rows = ["".join("1" if v else "0" for v in r) for r in m]
    json.dump(dict(cell=C_, x0=rx0, z0=rz0, nx=nx, nz=nz, rows=rows,
                   format="rows along +z, one char per cell along +x: 1 = mountain terrain mesh"),
              open(os.path.join(EXP, "region.json"), "w"), indent=0)
    print("region: %d of %dx%d cells (%.2f km2), origin (%.0f, %.0f)" % (m.sum(), nx, nz, m.sum() * C_ * C_ / 1e6, rx0, rz0))


def main():
    global CONFORM
    st, x, z, tx, tz, kappa = build_route()
    y, nat = profile(st, x, z)
    st, x, z, tx, tz, kappa, y, joint = beyond(st, x, z, tx, tz, kappa, y)
    sub = slice(0, None, 4)
    sub2 = slice(0, None, 16)
    s_ext = sstep(EXT_S0 - 40.0, EXT_S0 + 60.0, st[sub2])
    ext = (spatial.cKDTree(np.c_[x[sub2], z[sub2]]), x[sub2], z[sub2], y[sub2] - 0.8, raw_natural(x[sub2], z[sub2]), s_ext)
    CONFORM = (spatial.cKDTree(np.c_[x[sub], z[sub]]), y[sub] - 0.8, raw_natural(x[sub], z[sub]), z[sub], ext)
    nat = natural(x, z)
    bank_left, crown, e = cross_section(kappa, st)
    n = len(st)
    lx, lz = tz, -tx
    # cut / fill per side, 3 m outside the shoulder
    cutfill = np.zeros((n, 2))
    for s_i, sg in ((0, 1.0), (1, -1.0)):
        ox = x + lx * sg * (HALF + SHOULDER + 3.0)
        oz = z + lz * sg * (HALF + SHOULDER + 3.0)
        ey = surface_y(y, bank_left, crown, sg * HALF)
        cutfill[:, s_i] = natural(ox, oz) - ey
    cf = ndimage.gaussian_filter1d(cutfill, 4.0, axis=0)
    wall = cf > WALL_TRIGGER
    wall = ndimage.binary_closing(wall, np.ones((9, 1)))            # no 3 m gaps between walls
    wall = ndimage.binary_opening(wall, np.ones((21, 1)))           # no stubs: a wall runs at least ~21 m
    wall_h = np.clip(cf * 0.85, 1.5, WALL_MAX) * wall
    wall_h = ndimage.gaussian_filter1d(wall_h, 3.0, axis=0) * wall
    # taper over the last 5 m of each run (the wall and the cut behind it step down together)
    for sd in range(2):
        lab, nl = ndimage.label(wall[:, sd])
        for k in range(1, nl + 1):
            ii = np.nonzero(lab == k)[0]
            de = np.minimum(st[ii] - st[ii[0]], st[ii[-1]] - st[ii])
            wall_h[ii, sd] *= np.clip(0.35 + 0.65 * de / 5.0, 0.35, 1.0)
    ditch = (cf > 0.4) & (st[:, None] > 14.0)
    ditch = ndimage.binary_closing(ditch, np.ones((15, 1))) & (st[:, None] > 14.0)
    # Phase 8.4: the bridge over the stream gully (deck from where the gully is 1.5 m deep at the
    # centre line, + 9 m each way onto the abutments)
    gc = gully(x, z)
    bridge = ndimage.binary_dilation(gc > 1.5, np.ones(19))
    sea = np.zeros(n, bool)                              # Phase 10: the long bridge over the bay
    wi = np.nonzero((np.arange(n) >= joint) & (nat < y - 2.6) & (np.abs((x - BAY_C[0]) * BAY_U[0] + (z - BAY_C[1]) * BAY_U[1]) < 235.0))[0]
    sea[wi[0] - 7:wi[-1] + 8] = True
    bridge |= sea
    print("bay bridge: s %d-%d, %d m, deck at %.1f m, water at %.1f m" % (wi[0] - 7, wi[-1] + 7, sea.sum(), BRIDGE_Y, BAY_Y))
    for sd in range(2):
        wall[bridge, sd] = False
        ditch[bridge, sd] = False
    wall_h = wall_h * wall
    # the rock shed (avalanche gallery): over the 80 m of leg C with the deepest uphill cut. Its
    # uphill side is a retaining wall carrying the roof; columns on the valley side.
    legc = (z < -975.0) & (z > -1150.0) & (x > -40.0) & (x < 500.0) & (np.abs(kappa) < 1.0 / 250.0)
    up_side = np.where(cf[:, 0] > cf[:, 1], 0, 1)
    upcut = cf[np.arange(n), up_side]
    best, shed_i = -1e9, None
    for i0 in np.nonzero(legc)[0]:
        win = np.arange(i0, min(n, i0 + 80))
        if not legc[win].all():
            continue
        m_ = upcut[win].mean()
        if m_ > best:
            best, shed_i = m_, win
    shed = np.zeros(n, bool)
    shed_side = 1
    if shed_i is not None:
        shed[shed_i] = True
        shed_side = int(np.bincount(up_side[shed_i]).argmax())
        lo, hi = shed_i[0] - 6, shed_i[-1] + 6       # the wall runs a little past the roof
        wall[lo:hi, shed_side] = True
        wall_h[lo:hi, shed_side] = np.maximum(wall_h[lo:hi, shed_side], 5.9)
        ditch[shed_i, shed_side] = False
        print("rock shed: s %.0f-%.0f m, uphill side %s, mean cut %.1f m" % (st[shed_i[0]], st[shed_i[-1]], "LR"[shed_side], best))
    R = 1.0 / np.maximum(np.abs(kappa), 1e-6)
    turn_left = ndimage.gaussian_filter1d(kappa, 6.0) > 0
    outer_side = np.where(turn_left, 1, 0)        # turning left: outside is the right side (1)
    guard = (cf < -1.2)
    tight = R < 90.0
    guard[np.arange(n), outer_side] |= tight & (cf[np.arange(n), outer_side] < 0.8)
    guard &= ~wall
    guard[st < 20] = False
    guard = ndimage.binary_closing(guard, np.ones((13, 1)))
    guard = ndimage.binary_opening(guard, np.ones((11, 1)))
    guard[shed] = False                                  # the shed's columns and curb take over
    for sd in range(2):
        guard[bridge, sd] = False                        # parapets on the bridge
    # markings: dashed white centre on the gentle parts, solid yellow (no passing) in the bends
    no_pass = ndimage.binary_dilation(R < 160.0, np.ones(61)) | (st > st[-1] - 30)
    # Phase 8.4: the scenic lay-by (where the first section ended), on the valley side
    i_lb = int(np.argmin(np.hypot(x - LAYBY_AT[0], z - LAYBY_AT[1])))
    lb_side = 1 if cf[i_lb, 0] < cf[i_lb, 1] else -1        # +1 left, -1 right: the lower side
    lb_sd = 0 if lb_side > 0 else 1
    hw = (LAYBY_W + 0.6) / 2.0
    lxl, lzl = tz[i_lb], -tx[i_lb]
    clat = lb_side * (HALF - 0.6 + hw)
    pad_rng = np.abs(st - st[i_lb]) < LAYBY_LEN / 2 + 8.0
    eyl = surface_y(y, bank_left, crown, lb_side * HALF)
    layby = dict(s=float(st[i_lb]), cx=float(x[i_lb] + lxl * clat), cz=float(z[i_lb] + lzl * clat), ux=float(tx[i_lb]), uz=float(tz[i_lb]),
                 half_length=LAYBY_LEN / 2, half_width=hw, radius=LAYBY_R, side=lb_side,
                 edge_s=[float(v) for v in st[pad_rng]], edge_y=[float(v) for v in eyl[pad_rng]])
    ditch[pad_rng, lb_sd] = False
    wall[pad_rng, lb_sd] = False
    # scenic opening: the ridge road around the lay-by, downhill side
    scenic = np.abs(st - st[i_lb]) < 110.0
    # plaza at the end, continuing the road's heading
    ux, uz = tx[-1], tz[-1]
    plaza = dict(cx=float(x[-1] + ux * PLAZA_LEN / 2), cz=float(z[-1] + uz * PLAZA_LEN / 2), ux=float(ux), uz=float(uz),
                 y=float(y[-1]), length=PLAZA_LEN, half_width=PLAZA_HALFW, corner_radius=PLAZA_R)
    # the hill side of the plaza (qb > 0 along (-uz, ux) when hill = +1)
    pcx, pcz = plaza["cx"], plaza["cz"]
    hs = natural(np.array([pcx - uz * 22.0, pcx + uz * 22.0]), np.array([pcz + ux * 22.0, pcz - ux * 22.0]))
    plaza["hill"] = 1 if hs[0] > hs[1] else -1
    guard[pad_rng, lb_sd] = False
    # Phase 10: level yards for the houses, at the height of the road's edge
    yards, houses = [], []
    for dist, sg, model, hl, hwid in HOUSES:
        i = joint - 1 + int(dist)
        sd = 0 if sg > 0 else 1
        latc = sg * (HALF + SHOULDER + 1.2 + hwid)
        hx, hz = x[i] + tz[i] * latc, z[i] - tx[i] * latc
        rng_ = np.abs(st - st[i]) < hl + 5.0
        ylev = float(surface_y(y, bank_left, crown, sg * HALF)[i] - 0.05)
        yards.append(dict(s=float(st[i]), cx=float(hx), cz=float(hz), ux=float(tx[i]), uz=float(tz[i]), half_length=hl, half_width=hwid + 0.9, radius=3.0, side=sg,
                          edge_s=[float(st[0]), float(st[-1])], edge_y=[ylev, ylev]))
        houses.append(dict(model=model, s=float(st[i]), side=sg, x=float(hx + tz[i] * sg * 1.2), z=float(hz - tx[i] * sg * 1.2), y=ylev - 0.03, fx=float(-sg * tz[i]), fz=float(sg * tx[i]), hl=hl, hw=hwid))
        ditch[rng_, sd] = False; wall[rng_, sd] = False; guard[rng_, sd] = False
    ditch[joint:] = False
    wall[joint:] = False                                 # planted banks instead of concrete beyond the old summit
    wall_h = wall_h * wall
    cl = dict(joint=joint, s=st, x=x, z=z, y=y, tx=tx, tz=tz, bank_left=bank_left, crown=crown, wall=wall, wall_h=wall_h, ditch=ditch,
              bridge=bridge, pads=[layby] + yards)
    hdr, H, W, N = grade(cl, plaza)
    os.makedirs(EXP, exist_ok=True)
    H.tofile(os.path.join(EXP, "terrain_near.f32")); W.tofile(os.path.join(EXP, "terrain_near_w.f32"))
    json.dump(dict(hdr, format="float32 row-major, rows along +z; absolute heights; *_w.f32 = blend weight"), open(os.path.join(EXP, "terrain_near.f32.json"), "w"))
    # far relief (added to the base landscape everywhere north of the estate)
    fx0, fz0, fst, fnx, fnz = -2400.0, -4000.0, 8.0, 601, 501
    FX, FZ = np.meshgrid(fx0 + np.arange(fnx) * fst, fz0 + np.arange(fnz) * fst)
    rel = relief(FX, FZ)
    bf = base_far(np.clip(FX, -2399, 2399), np.clip(FZ, -3999, -1)).reshape(FX.shape)
    rel = np.where(FZ < -1100.0, basin(FX, FZ, bf + rel) - bf, rel)                  # Phase 10: the bay beyond the near grid
    rel.astype(np.float32).tofile(os.path.join(EXP, "terrain_far.f32"))
    json.dump(dict(x0=fx0, z0=fz0, nx=fnx, nz=fnz, step=fst, format="float32 relief added to the base landscape"), open(os.path.join(EXP, "terrain_far.f32.json"), "w"))
    samples = []
    for i in range(n):
        samples.append(dict(s=round(float(st[i]), 3), p=[round(float(x[i]), 4), round(float(y[i]), 4), round(float(z[i]), 4)],
                            t=[round(float(tx[i]), 5), round(float(tz[i]), 5)], k=round(float(kappa[i]), 6),
                            bank_left=round(float(bank_left[i]), 5), crown=round(float(crown[i]), 5),
                            cut=[round(float(cf[i, 0]), 2), round(float(cf[i, 1]), 2)],
                            wall=[float(round(wall_h[i, 0], 2)), float(round(wall_h[i, 1], 2))],
                            ditch=[bool(ditch[i, 0]), bool(ditch[i, 1])], guard=[bool(guard[i, 0]), bool(guard[i, 1])],
                            no_pass=bool(no_pass[i]), scenic=bool(scenic[i]), bridge=bool(bridge[i]), sea=bool(sea[i]), shed=bool(shed[i])))
    meta = dict(units="metres", axes="OpenGL: +X east, +Y up, +Z south; lateral offsets along left = (tz, -tx)",
                half_width=HALF, shoulder=SHOULDER, ditch_width=DITCH_W, under=UNDER, junction=JUNCTION,
                length=float(st[-1]), plaza=plaza, layby=layby, shed_side=shed_side, joint=int(joint), houses=houses,
                bay=dict(cx=BAY_C[0], cz=BAY_C[1], ux=BAY_U[0], uz=BAY_U[1], y=BAY_Y, isles=BAY_ISLES), samples=samples)
    # water cells for the surface mesh (build_world_blender.py): 8 m squares that touch the water
    wx, wz = np.meshgrid(np.arange(BAY_C[0] - 640.0, BAY_C[0] + 640.0, 8.0) + 4.0, np.arange(BAY_C[1] - 840.0, BAY_C[1] + 260.0, 8.0) + 4.0)
    m_ = bay_sdf(wx, wz) < 9.0
    meta["bay"]["cells"] = [[round(float(a), 1), round(float(b), 1)] for a, b in zip(wx[m_], wz[m_])]
    json.dump(meta, open(os.path.join(EXP, "centerline.json"), "w"))
    write_region(x, z, hdr)
    # report
    grade_pc = np.diff(y) / DS * 100
    print("route %.0f m, rise %.1f m, max grade %.1f %%, min radius %.0f m, max e %.1f %%" % (st[-1], y[-1] - y[0], np.abs(grade_pc).max(), (1 / np.abs(kappa).max()), e.max() * 100))
    print("cut max %.1f m, fill max %.1f m, wall %d m (L) %d m (R), ditch %d/%d m, guard %d/%d m" % (cf.max(), -cf.min(), wall[:, 0].sum(), wall[:, 1].sum(), ditch[:, 0].sum(), ditch[:, 1].sum(), guard[:, 0].sum(), guard[:, 1].sum()))
    print("terrain grid %dx%d at %.1f m, origin (%.1f, %.1f)" % (hdr["nx"], hdr["nz"], hdr["step"], hdr["x0"], hdr["z0"]))
    for i in range(0, n, 50):
        print("  s %5.0f  (%6.1f, %6.1f)  y %5.1f  nat %5.1f  R %6.0f  e %4.1f%%  cut L %5.1f R %5.1f  wall %s ditch %s guard %s" % (
            st[i], x[i], z[i], y[i], nat[i], min(R[i], 9999), e[i] * 100, cf[i, 0], cf[i, 1], wall[i].astype(int), ditch[i].astype(int), guard[i].astype(int)))
    if "--preview" in sys.argv:
        out = sys.argv[sys.argv.index("--preview") + 1]
        from PIL import Image, ImageDraw
        gx, gz = np.gradient(H, hdr["step"])
        nrm = np.dstack([-gx, -gz, np.ones_like(H)]); nrm /= np.linalg.norm(nrm, axis=2, keepdims=True)
        L = np.array([-0.5, 0.6, 0.62]); L /= np.linalg.norm(L)
        sh = np.clip(nrm @ L, 0, 1)
        t = np.clip((H + 5) / 240.0, 0, 1)
        rgb = np.dstack([0.3 + 0.5 * t, 0.5 + 0.3 * t, 0.3 + 0.3 * t]) * (0.3 + 0.7 * sh[..., None])
        diff = H - N
        rgb[..., 0] += np.clip(-diff / 6, 0, 0.6); rgb[..., 2] += np.clip(diff / 6, 0, 0.6)   # red cut, blue fill
        c5 = (np.floor(H / 5) != np.floor(np.roll(H, 1, 0) / 5)) | (np.floor(H / 5) != np.floor(np.roll(H, 1, 1) / 5))
        rgb[c5] *= 0.6
        img = Image.fromarray((np.clip(rgb, 0, 1) * 255).astype(np.uint8))
        d = ImageDraw.Draw(img)
        P = lambda xx, zz: ((xx - hdr["x0"]) / hdr["step"], (zz - hdr["z0"]) / hdr["step"])
        for i in range(0, n, 50):
            d.text(P(x[i] + 6, z[i]), "%d" % st[i], fill=(255, 255, 0))
        img = img.resize((img.width // 2, img.height // 2))
        img.save(out)
        print("preview", out)


if __name__ == "__main__":
    main()
