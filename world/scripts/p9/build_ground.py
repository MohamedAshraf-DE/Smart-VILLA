"""Phase 9 ground materials: py -3.12 world/scripts/p9/build_ground.py [textures] [site]

textures  six Poly Haven scans (CC0) with the height map in the alpha channel and a common exposure
          -> assets/textures/p9_ground/<n>_ah.png, <n>_n.jpg  (copied into texture arrays by the engine)
site      what the planted forest does to the ground -> world/export/ground_site.png
          R grass and moss, G fallen maple leaves, B canopy cover (light lost under the trees), A road shoulder
"""
import json, os, shutil, sys
import cv2
import numpy as np
from scipy import ndimage
ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..")); TX = os.path.join(ROOT, "assets", "textures"); OUT = os.path.join(TX, "p9_ground"); EX = os.path.join(ROOT, "world", "export")
# scan, mean colour it is brought to (linear), saturation kept
LAYERS = [("forest_leaves_04", (.088, .062, .040), .62), ("forrest_ground_01", (.070, .080, .040), .85), ("leaves_forest_ground", (.115, .082, .048), .85),
          ("rocks_ground_08", (.120, .096, .072), .80), ("mossy_rock", (.105, .108, .088), .75), ("leafy_grass", (.072, .088, .036), .85)]
lin = lambda x: np.where(x <= .04045, x / 12.92, ((x + .055) / 1.055) ** 2.4); srgb = lambda x: np.where(x <= .0031308, x * 12.92, 1.055 * np.maximum(x, 1e-9) ** (1 / 2.4) - .055)


def textures():
    os.makedirs(OUT, exist_ok=True)
    for i, (n, mean, sat) in enumerate(LAYERS):
        f = lambda m: os.path.join(TX, n, "%s_%s_2k.jpg" % (n, m)); c = lin(cv2.imread(f("diffuse"))[..., ::-1].astype(np.float32) / 255)
        l = c @ np.array([.2126, .7152, .0722], np.float32); low = cv2.GaussianBlur(np.tile(l, (3, 3)), (0, 0), 180)[2048:4096, 2048:4096] if l.shape[0] == 2048 else l.mean()
        c = c * (l.mean() / np.maximum(low, 1e-3))[..., None] ** .7                                  # even out large light and dark areas (they show the tiling)
        l = c @ np.array([.2126, .7152, .0722], np.float32); c = l[..., None] + (c - l[..., None]) * sat; c = np.clip(c * (np.array(mean) / c.mean((0, 1))), 0, 1)
        if os.path.exists(f("displacement")): h = cv2.imread(f("displacement"), 0).astype(np.float32)
        else: h = cv2.GaussianBlur(l, (0, 0), 2.0); h = h - cv2.GaussianBlur(l, (0, 0), 60)
        lo, hi = np.percentile(h, [1, 99]); h = np.clip((h - lo) / (hi - lo), 0, 1)
        cv2.imwrite(os.path.join(OUT, "%d_ah.png" % i), (np.dstack([srgb(c)[..., ::-1], h]) * 255 + .5).astype(np.uint8)); shutil.copyfile(f("nor_gl"), os.path.join(OUT, "%d_n.jpg" % i)); print(i, n, c.shape)


def site():
    S = json.load(open(os.path.join(EX, "pcg", "site.json"))); X0, Z0, W, D = -1240.0, -1700.0, 1980.0, 1660.0; w, h = 3072, 2560; F = json.load(open(os.path.join(EX, "forest.json"))); I = np.array(F["instances"]).reshape(-1, 6); sp = np.array(F["species"])[I[:, 0].astype(int)]
    px = lambda x, z: ((x - X0) / W * w, (z - Z0) / D * h); cell = (W / w, D / h)

    def splat(mask, radius, weight=1.0):
        a = np.zeros((h, w), np.float32); u, v = px(I[mask, 1], I[mask, 3]); ok = (u >= 0) & (v >= 0) & (u < w) & (v < h); np.add.at(a, (v[ok].astype(int), u[ok].astype(int)), np.broadcast_to(weight, mask.sum())[ok] if np.ndim(weight) else weight)
        return ndimage.gaussian_filter(a, (radius / cell[1], radius / cell[0])) * (2 * np.pi * radius ** 2) / (cell[0] * cell[1])
    has = lambda *k: np.array([any(s.startswith(q) for q in k) for s in sp]); big = has("fir_tree", "pine_tree", "sugi"); maple = has("maple")
    canopy = 1 - np.exp(-(splat(big, 2.6) * .55 + splat(maple, 2.8) * .4 + splat(has("shrub", "bush", "fir_sapling", "pine_sapling"), .8) * .3)); leaves = 1 - np.exp(-splat(maple, 3.6) * .9)
    grass = 1 - np.exp(-(splat(has("grass", "meadow", "celandine"), 1.0) * .55 + splat(has("fern", "periwinkle", "herb"), 1.0) * .25)); m = cv2.imread(os.path.join(EX, "pcg", "site.png"), cv2.IMREAD_UNCHANGED)
    z, x = np.mgrid[0:h, 0:w]; mx = ((x + .5) * cell[0] + X0 - S["x0"]) / S["width"] * m.shape[1]; mz = ((z + .5) * cell[1] + Z0 - S["z0"]) / S["depth"] * m.shape[0]; R = cv2.remap(m[..., 2], mx.astype(np.float32), mz.astype(np.float32), cv2.INTER_LINEAR, borderValue=255).astype(np.float32) / 255 * 127.5; wet = cv2.remap(m[..., 0], mx.astype(np.float32), mz.astype(np.float32), cv2.INTER_LINEAR).astype(np.float32) / 255
    shoulder = np.clip((6.4 - R) / 1.6, 0, 1); grass = np.clip(grass * (.75 + .5 * wet), 0, 1)
    lit = ndimage.gaussian_filter(np.random.default_rng(11).standard_normal((h, w)).astype(np.float32), 2.6); lit = np.clip(.45 + lit / lit.std() * .38, 0, 1)      # Phase 10: leaves blown against the road's edges
    leaves = np.maximum(leaves, np.clip((8.5 - R) / 3.5, 0, 1) * lit * .62)
    img = np.dstack([srgb(canopy), srgb(leaves), srgb(grass), shoulder]); cv2.imwrite(os.path.join(EX, "ground_site.png"), (np.clip(img, 0, 1) * 255 + .5).astype(np.uint8)); print("site: canopy %.2f leaves %.2f grass %.2f" % (canopy.mean(), leaves.mean(), grass.mean()))


for a in sys.argv[1:] or ["textures", "site"]: dict(textures=textures, site=site)[a]()
