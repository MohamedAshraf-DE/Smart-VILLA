"""Phase 8: forest and roadside scatter for the mountain road -> world/export/forest.json

  py -3.12 -I world/scripts/scatter_forest.py [--preview out.png]

Engine-independent placement data (species, x, y, z, yaw, scale) on the graded terrain
(terrain_near.f32) using the road design (centerline.json):

  * sugi (Japanese cedar) plantations: stands from a low-frequency mask, trees in rows
    (4.6 m, each stand at its own angle) - the dark trunk walls of the reference
  * mixed forest elsewhere: older cedars, young conifers, autumn maples
  * forest edge along the road (6.5 - 16 m): maples and young conifers - the colour seen
    from the car
  * understorey: ferns and shrubs under the trees, weeds on the verges, mossy rocks,
    stumps, dead wood and root plates in the plantations
  * kept open: the road corridor, the ditches and walls, the junction at the estate gate,
    the turnaround plaza and the scenic opening on the downhill side of the ridge road
"""
import json, math, os, sys
import numpy as np
from scipy import spatial

HERE = os.path.dirname(os.path.abspath(__file__))
EXP = os.path.normpath(os.path.join(HERE, "..", "export"))
rng = np.random.default_rng(8)


def load_grid(name):
    h = json.load(open(os.path.join(EXP, name + ".json"), encoding="utf-8"))
    a = np.fromfile(os.path.join(EXP, name), dtype=np.float32).reshape(h["nz"], h["nx"])
    return h, a


hdr, H = load_grid("terrain_near.f32")
W = np.fromfile(os.path.join(EXP, "terrain_near_w.f32"), dtype=np.float32).reshape(H.shape)
cl = json.load(open(os.path.join(EXP, "centerline.json"), encoding="utf-8"))
S = cl["samples"]
P = np.array([s["p"] for s in S])
T = np.array([s["t"] for s in S])
stn = np.array([s["s"] for s in S])
cut = np.array([s["cut"] for s in S])
wall = np.array([s["wall"] for s in S])
scenic = np.array([s["scenic"] for s in S])
tree = spatial.cKDTree(P[:, [0, 2]])
plaza = cl["plaza"]
L_END = stn[-1]

# region of the mountain terrain mesh (MountainWorld.cpp): 24 m cells from region.json
# (design_world.py); RX0.. are its bounds
_rg = json.load(open(os.path.join(EXP, "region.json"), encoding="utf-8"))
RMASK = np.array([[c == "1" for c in r] for r in _rg["rows"]], dtype=bool)
RC, RGX0, RGZ0 = _rg["cell"], _rg["x0"], _rg["z0"]
_iz, _ix = np.nonzero(RMASK)
RX0, RX1 = RGX0 + _ix.min() * RC, RGX0 + (_ix.max() + 1) * RC
RZ0, RZ1 = RGZ0 + _iz.min() * RC, RGZ0 + (_iz.max() + 1) * RC
LAYBY = cl.get("layby")


def in_region(x, z, margin=2.0):
    """Inside the region, at least `margin` from its outline (rings render outside it)."""
    ok = np.ones(np.shape(x), bool)
    for dx, dz in ((margin, 0), (-margin, 0), (0, margin), (0, -margin)):
        fx = np.floor((x + dx - RGX0) / RC).astype(int); fz = np.floor((z + dz - RGZ0) / RC).astype(int)
        inside = (fx >= 0) & (fz >= 0) & (fx < RMASK.shape[1]) & (fz < RMASK.shape[0])
        ok &= inside & RMASK[np.clip(fz, 0, RMASK.shape[0] - 1), np.clip(fx, 0, RMASK.shape[1] - 1)]
    return ok


def height(x, z):
    fx = (x - hdr["x0"]) / hdr["step"]; fz = (z - hdr["z0"]) / hdr["step"]
    i = np.clip(np.floor(fx).astype(int), 0, hdr["nx"] - 2); j = np.clip(np.floor(fz).astype(int), 0, hdr["nz"] - 2)
    tx = fx - i; tz = fz - j
    a = H[j, i] + (H[j, i + 1] - H[j, i]) * tx
    b = H[j + 1, i] + (H[j + 1, i + 1] - H[j + 1, i]) * tx
    return a + (b - a) * tz


def slope(x, z):
    e = 1.0
    gx = (height(x + e, z) - height(x - e, z)) / (2 * e)
    gz = (height(x, z + e) - height(x, z - e)) / (2 * e)
    return np.hypot(gx, gz)


def vnoise(x, z, scale, seed):
    """Smooth value noise (bicubic of a hashed lattice), 0..1."""
    r = np.random.default_rng(seed)
    lat = r.random((64, 64))
    fx = x / scale + 7.3; fz = z / scale + 3.1
    i = np.floor(fx).astype(int); j = np.floor(fz).astype(int)
    tx = fx - i; tz = fz - j
    tx = tx * tx * (3 - 2 * tx); tz = tz * tz * (3 - 2 * tz)
    g = lambda a, b: lat[b % 64, a % 64]
    return (g(i, j) * (1 - tx) + g(i + 1, j) * tx) * (1 - tz) + (g(i, j + 1) * (1 - tx) + g(i + 1, j + 1) * tx) * tz


def road_info(x, z):
    d, k = tree.query(np.c_[x, z])
    lx, lz = T[k, 1], -T[k, 0]
    lat = (x - P[k, 0]) * lx + (z - P[k, 2]) * lz
    side = np.where(lat >= 0, 0, 1)
    return d, k, lat, side


def in_plaza(x, z, margin):
    qa = (x - plaza["cx"]) * plaza["ux"] + (z - plaza["cz"]) * plaza["uz"]
    qb = -(x - plaza["cx"]) * plaza["uz"] + (z - plaza["cz"]) * plaza["ux"]
    return (np.abs(qa) < plaza["length"] / 2 + margin) & (np.abs(qb) < plaza["half_width"] + margin)


def in_pad(x, z, pad, margin):
    qa = (x - pad["cx"]) * pad["ux"] + (z - pad["cz"]) * pad["uz"]
    qb = -(x - pad["cx"]) * pad["uz"] + (z - pad["cz"]) * pad["ux"]
    return (np.abs(qa) < pad["half_length"] + margin) & (np.abs(qb) < pad["half_width"] + margin)


def jitter_grid(spacing, jit, angle=0.0, offset=(0.0, 0.0)):
    xs = np.arange(RX0 - 200, RX1 + 200, spacing); zs = np.arange(RZ0 - 200, RZ1 + 200, spacing)
    X, Z = np.meshgrid(xs, zs)
    X = X.ravel() + offset[0]; Z = Z.ravel() + offset[1]
    c, s = math.cos(angle), math.sin(angle)
    cx, cz = (RX0 + RX1) / 2, (RZ0 + RZ1) / 2
    X, Z = cx + (X - cx) * c - (Z - cz) * s, cz + (X - cx) * s + (Z - cz) * c
    X = X + rng.uniform(-jit, jit, X.shape); Z = Z + rng.uniform(-jit, jit, Z.shape)
    m = (X > RX0 + 2) & (X < RX1 - 2) & (Z > RZ0 + 2) & (Z < RZ1 - 2)
    X, Z = X[m], Z[m]
    m = in_region(X, Z)
    return X[m], Z[m]


ROCKS = ["rock_%02d" % k for k in range(1, 14)]   # single rocks (prepare_forest.py splits the two Poly Haven sets)
SPECIES = ["sugi_a", "sugi_b", "sugi_c", "conifer_young", "maple_red", "maple_yellow", "maple_orange", "maple_orange2",
           "fern", "shrub_a", "shrub_b", "nettle", "weed", "stump", "deadwood", "roots"] + ROCKS + ["grass_tall", "grass_clump"]
SP = {n: i for i, n in enumerate(SPECIES)}
out = []   # (species, x, y, z, yaw, scale)


def valley_w(x, z):
    """The scenic valley below the ridge road (design_world.scenic_valley): kept clear of tall trees."""
    a = (x - 205.0) * -0.136 + (z + 497.0) * 0.991
    b = -(x - 205.0) * 0.991 + (z + 497.0) * -0.136
    return np.clip((a - 10.0) / 25.0, 0, 1) * (a < 320) * np.exp(-(b / (28.0 + 0.12 * np.maximum(a, 0.0))) ** 2)


def common_mask(x, z, dmin, tall=True):
    d, k, lat, side = road_info(x, z)
    ok = d > dmin
    ok &= ~in_plaza(x, z, 4.0)
    if LAYBY:
        ok &= ~in_pad(x, z, LAYBY, 2.5)
    ok &= z < -58.0                                   # the gate junction stays open
    wl = wall[k, side] > 0
    ok &= ~(wl & (d < 8.5))                           # nothing on the wall face / its foot
    # scenic opening: the downhill side of the ridge road stays clear down the slope
    y = height(x, z); yr = P[k, 1]
    sc = scenic[k] & (y < yr + 1.0)
    if tall:
        ok &= valley_w(x, z) < 0.4
    return ok, d, k, lat, side, y, sc


# the Poly Haven understorey is authored small (0.2 - 0.4 m): scale to woodland size
SIZE = {"fern": 1.5, "shrub_a": 2.6, "shrub_b": 4.5, "nettle": 4.0, "weed": 5.0, "stump": 1.0, "deadwood": 1.0, "roots": 0.8,
        "grass_tall": 1.35, "grass_clump": 2.2}


def emit(sp_names, x, y, z, scale_lo, scale_hi, sink=0.1):
    names = np.asarray(sp_names)
    for n, xx, yy, zz in zip(names, x, y, z):
        out.append((SP[n], float(xx), float(yy - sink), float(zz), float(rng.uniform(0, 360)),
                    float(rng.uniform(scale_lo, scale_hi) * SIZE.get(str(n), 1.0))))


# --- 1. plantations: stands of sugi in rows -------------------------------------------------
stand = vnoise(*np.meshgrid([0], [0]), 1, 1)  # warm-up (unused)
plant_xs, plant_zs = [], []
for ang, off in ((0.35, (0.0, 0.0)), (1.1, (1.7, 2.3)), (-0.6, (3.1, 0.9))):
    X, Z = jitter_grid(4.6, 0.55, ang, off)
    sel = vnoise(X, Z, 150.0, 5) > 0.5                       # stand mask
    pick = np.floor(vnoise(X, Z, 90.0, 9) * 3).astype(int)    # which of the three angle sets owns this area
    own = pick == [0.35, 1.1, -0.6].index(ang)
    X, Z = X[sel & own], Z[sel & own]
    plant_xs.append(X); plant_zs.append(Z)
X = np.concatenate(plant_xs); Z = np.concatenate(plant_zs)
ok, d, k, lat, side, y, sc = common_mask(X, Z, 13.0)
ok &= slope(X, Z) < 1.1
ok &= ~(sc & (d < 140))
X, Z, y = X[ok], Z[ok], y[ok]
emit(rng.choice(["sugi_a", "sugi_b", "sugi_c"], len(X)), X, y, Z, 0.82, 1.12, 0.15)
n_plant = len(X)
plant_tree = spatial.cKDTree(np.c_[X, Z])

# --- 2. mixed forest outside the plantations -------------------------------------------------
X, Z = jitter_grid(6.2, 2.2)
in_stand = vnoise(X, Z, 150.0, 5) > 0.47
ok, d, k, lat, side, y, sc = common_mask(X, Z, 16.0)
ok &= ~in_stand & (slope(X, Z) < 1.1) & ~(sc & (d < 140))
X, Z, y = X[ok], Z[ok], y[ok]
r = rng.random(len(X))
autumn = vnoise(X, Z, 60.0, 13)                                # maples come in groves
names = np.where(r < 0.25 + 0.4 * autumn, rng.choice(["maple_red", "maple_yellow", "maple_orange", "maple_orange2"], len(X)),
                 np.where(r < 0.75, rng.choice(["sugi_a", "sugi_b", "sugi_c"], len(X)), "conifer_young"))
scale = np.where(np.char.startswith(names.astype(str), "maple"), 1.0, 1.0)
emit(names, X, y, Z, 0.8, 1.15, 0.15)
n_mixed = len(X)

# --- 3. the forest edge along the road --------------------------------------------------------
X, Z = jitter_grid(5.0, 2.0, 0.2, (1.3, 0.4))
ok, d, k, lat, side, y, sc = common_mask(X, Z, 6.8)
ok &= (d < 16.0) & (slope(X, Z) < 0.9) & ~sc
ok &= rng.random(len(X)) < 0.55
X, Z, y = X[ok], Z[ok], y[ok]
r = rng.random(len(X))
names = np.where(r < 0.62, rng.choice(["maple_red", "maple_yellow", "maple_orange", "maple_orange2"], len(X)),
                 np.where(r < 0.85, "conifer_young", rng.choice(["sugi_a", "sugi_b", "sugi_c"], len(X))))
emit(names, X, y, Z, 0.75, 1.05, 0.12)
n_edge = len(X)

# --- 4. understorey -----------------------------------------------------------------------------
X, Z = jitter_grid(2.6, 1.2, 0.5, (0.6, 1.1))
ok, d, k, lat, side, y, sc = common_mask(X, Z, 5.4, tall=False)
sl = slope(X, Z)
ok &= (d < 70.0) & (sl < 1.2)
dens = np.clip(1.0 - (d - 5.4) / 70.0, 0.15, 1.0) * (0.35 + 0.65 * vnoise(X, Z, 18.0, 21))
ok &= rng.random(len(X)) < dens * 0.8
X, Z, y, d, sl = X[ok], Z[ok], y[ok], d[ok], sl[ok]
r = rng.random(len(X))
names = np.where(r < 0.50, "fern", np.where(r < 0.74, "shrub_a", np.where(r < 0.90, "shrub_b",
                 np.where(r < 0.94, "stump", np.where(r < 0.98, "deadwood", "roots")))))
names = np.where((d < 7.5) & (r < 0.6), np.where(r < 0.3, "weed", "nettle"), names)   # verges: weeds and nettles
emit(names, X, y, Z, 0.7, 1.3, 0.04)
n_under = len(X)

# --- 4b. the verges: knee-high weed banks along both shoulders (the reference: no bare soil
#         beside a Japanese mountain road, the grass and weeds grow up to the guardrail) ---------
X, Z = jitter_grid(0.8, 0.35, 0.3, (0.3, 0.7))
ok, d, k, lat, side, y, sc = common_mask(X, Z, 4.7, tall=False)
ok &= (d < 8.5) & (slope(X, Z) < 1.3)
patch = vnoise(X, Z, 6.0, 41)
ok &= rng.random(len(X)) < np.clip(0.35 + 0.9 * patch, 0.0, 0.95) * np.clip((9.5 - d) / 2.5, 0.3, 1.0)
X, Z, y, patch = X[ok], Z[ok], y[ok], patch[ok]
r = rng.random(len(X))
# tall grass dominates, with weed and nettle stands in the damper patches
names = np.where(r < 0.48, "grass_tall", np.where(r < 0.66, "grass_clump",
                 np.where(patch > 0.6, np.where(r < 0.84, "nettle", "fern"), np.where(r < 0.84, "weed", "shrub_a"))))
emit(names, X, y, Z, 0.75, 1.35, 0.03)
n_verge = len(X)

# --- 4c. the forest floor: fern beds and shrub thickets in patches, weedy tufts in the meadow ----
X, Z = jitter_grid(1.9, 0.85, 0.2, (0.9, 0.4))
ok, d, k, lat, side, y, sc = common_mask(X, Z, 9.0, tall=False)
ok &= (d < 95.0) & (slope(X, Z) < 1.0)
bed = vnoise(X, Z, 11.0, 51)
ok &= bed > 0.58
X, Z, y, vw = X[ok], Z[ok], y[ok], valley_w(X[ok], Z[ok])
r = rng.random(len(X))
names = np.where(vw > 0.4, np.where(r < 0.55, "grass_tall", np.where(r < 0.8, "grass_clump", "weed")),
                 np.where(r < 0.72, "fern", np.where(r < 0.9, "shrub_a", "shrub_b")))
emit(names, X, y, Z, 0.7, 1.3, 0.04)
n_beds = len(X)

# --- 5. rocks: clusters of single rocks (a large one with smaller ones around it) -----------------
X, Z = jitter_grid(16.0, 6.0, 0.9, (4.0, 2.0))
ok, d, k, lat, side, y, sc = common_mask(X, Z, 7.0, tall=False)
sl = slope(X, Z)
ok &= (sl < 0.75) & ~((d < 14.0) & (sl > 0.45))          # not on the steep cut and fill slopes by the road
ok &= vnoise(X, Z, 45.0, 31) > 0.45                      # outcrops come in places, not everywhere
X, Z = X[ok], Z[ok]
n_rock = 0
for cx, cz in zip(X, Z):
    m = int(rng.integers(1, 5))
    big = float(rng.uniform(0.7, 1.25))
    for j in range(m):
        if j == 0:
            x, z, sc_ = cx, cz, big
        else:
            a = rng.uniform(0, 2 * math.pi); rr = rng.uniform(1.4, 3.2) * big
            x, z, sc_ = cx + rr * math.cos(a), cz + rr * math.sin(a), big * float(rng.uniform(0.3, 0.6))
        okk, dd, *_ = common_mask(np.array([x]), np.array([z]), 6.5, tall=False)
        if not okk[0]:
            continue
        name = str(rng.choice(ROCKS))
        out.append((SP[name], float(x), float(height(np.array([x]), np.array([z]))[0]), float(z), float(rng.uniform(0, 360)), sc_))
        n_rock += 1

# --- 6. ground-cover map: where grass and moss grow on the forest floor ---------------------------
# An 8-bit weight map (1 m texels) the terrain shader blends a grass / moss layer with (any engine
# can use it as a landscape layer weight): full along the verges up to the shoulder, patches of
# moss and grass under the trees, less on steep cuts, none on the wall faces.
GC_X0, GC_Z0, GC_W, GC_H = -280.0, -1400.0, 1020, 1360   # metres (Phase 8.4: the switchbacks); pbr.frag GROUND_RECT matches
gx, gz = np.meshgrid(GC_X0 + 0.5 + np.arange(GC_W), GC_Z0 + 0.5 + np.arange(GC_H))
gx = gx.ravel(); gz = gz.ravel()
d, k = tree.query(np.c_[gx, gz])
side = (((gx - P[k, 0]) * T[k, 1] + (gz - P[k, 2]) * -T[k, 0]) > 0).astype(int)
sl = slope(gx, gz)
verge = np.clip((d - 4.35) / 0.5, 0, 1) * (1.0 - np.clip((d - 9.0) / 7.0, 0, 1))
floor_ = 0.08 + 0.62 * np.clip((vnoise(gx, gz, 9.0, 61) - 0.5) / 0.3, 0, 1)
cover = np.maximum(verge * (0.75 + 0.25 * vnoise(gx, gz, 3.0, 62)), floor_ * np.clip((d - 6.0) / 4.0, 0, 1))
cover *= 1.0 - np.clip((sl - 0.85) / 0.5, 0, 1) * 0.7
cover *= ~((wall[k, side] > 0) & (d < 8.5))
img = (np.clip(cover, 0, 1) * 255).astype(np.uint8).reshape(GC_H, GC_W)
from PIL import Image
Image.fromarray(np.flipud(img), "L").save(os.path.join(EXP, "groundcover.png"))   # loaders flip: last row = GC_Z0
print("groundcover.png %dx%d, mean cover %.2f" % (GC_W, GC_H, cover.mean()))

# --- write ----------------------------------------------------------------------------------------
TRUNK = {"sugi_a": 0.35, "sugi_b": 0.38, "sugi_c": 0.33, "conifer_young": 0.18, "maple_red": 0.2, "maple_yellow": 0.18,
         "maple_orange": 0.18, "maple_orange2": 0.18}
flat = []
for (sp, x, y, z, yaw, s) in out:
    flat += [sp, round(x, 3), round(y, 3), round(z, 3), round(yaw, 1), round(s, 3)]
# ground contact, per species at scale 1 (the engine seats every instance on the rendered terrain):
#   footprint  radius (m) sampled around the origin; the base goes to the lowest point under it
#   embed      how far (m) the object sinks below that lowest point (rocks partly buried)
#   tilt       0..1, how far it leans to the slope (logs lie on it, trees grow upright)
REPORT = json.load(open(os.path.join(HERE, "..", "..", "assets", "models", "p8", "forest_report.json"), encoding="utf-8"))
def contact(n):
    w, h = REPORT[n]["width"], REPORT[n]["height"]
    if n in TRUNK: return TRUNK[n] * 1.4, 0.12, 0.0
    if n.startswith("rock"): return 0.36 * w, 0.22 * h, 0.75
    if n == "deadwood": return 0.42 * w, 0.35 * h, 1.0
    if n in ("stump", "roots"): return 0.35 * w, 0.18 * h, 0.5
    return 0.25 * w, 0.04, 0.4
CONTACT = [contact(n) for n in SPECIES]
json.dump(dict(format="instances: flat [species index, x, y, z, yaw degrees, scale] (OpenGL axes, metres)",
               species=SPECIES, trunk_radius=[TRUNK.get(n, 0.0) for n in SPECIES],
               footprint=[round(c[0], 3) for c in CONTACT], embed=[round(c[1], 3) for c in CONTACT], tilt=[c[2] for c in CONTACT],
               instances=flat),
          open(os.path.join(EXP, "forest.json"), "w"))
cnt = {}
for o in out:
    cnt[SPECIES[o[0]]] = cnt.get(SPECIES[o[0]], 0) + 1
print("forest: %d plantation, %d mixed, %d edge trees, %d understorey, %d verge, %d floor beds, %d rocks; total %d"
      % (n_plant, n_mixed, n_edge, n_under, n_verge, n_beds, n_rock, len(out)))
print(" ", cnt)

if "--preview" in sys.argv:
    from PIL import Image, ImageDraw
    pth = sys.argv[sys.argv.index("--preview") + 1]
    sc_ = 2.0
    img = Image.new("RGB", (int((RX1 - RX0) * sc_), int((RZ1 - RZ0) * sc_)), (40, 40, 40))
    dr = ImageDraw.Draw(img)
    for p in P[::2]:
        dr.point(((p[0] - RX0) * sc_, (p[2] - RZ0) * sc_), fill=(200, 200, 200))
    col = {"sugi": (20, 90, 40), "conifer_young": (80, 160, 60), "maple": (220, 90, 30)}
    for (sp, x, y, z, yaw, s) in out:
        n = SPECIES[sp]
        c = col["sugi"] if n.startswith("sugi") else col["maple"] if n.startswith("maple") else col.get(n, (120, 120, 90))
        rr = 1.6 if (n.startswith("sugi") or n.startswith("maple") or n == "conifer_young") else 0.6
        dr.ellipse(((x - RX0) * sc_ - rr, (z - RZ0) * sc_ - rr, (x - RX0) * sc_ + rr, (z - RZ0) * sc_ + rr), fill=c)
    img.save(pth)
    print("preview", pth)
