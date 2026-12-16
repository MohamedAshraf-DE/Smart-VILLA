"""Phase 9: terrain masks for the Unreal PCG placement graph (py -3.12 -I world/unreal/make_masks.py)

Reads the final graded terrain and the road design, writes 1 m/texel RGBA masks to
world/export/pcg/ (top-left = (X0, Z0), +x right, +z down, OpenGL metres):

  site.png    R road distance / 127.5 m    G slope (rise/run) / 2    B moisture    A ground that may carry plants
  site2.png   R tall trees allowed   G open valley   B cut-slope side (above the road)   A = 255
"""
import json, os
import numpy as np
from scipy import ndimage, spatial
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__)); EXP = os.path.normpath(os.path.join(HERE, "..", "export"))
OUT = os.path.join(EXP, "pcg"); os.makedirs(OUT, exist_ok=True)
X0, Z0, W, D = -1240, -1700, 1980, 1660           # = GROUND_RECT of pbr.frag

h = json.load(open(os.path.join(EXP, "terrain_near.f32.json")))
H = np.fromfile(os.path.join(EXP, "terrain_near.f32"), np.float32).reshape(h["nz"], h["nx"])
gx, gz = np.meshgrid(X0 + .5 + np.arange(W), Z0 + .5 + np.arange(D))


def sample(a, x, z):
    return ndimage.map_coordinates(a, [(z - h["z0"]) / h["step"], (x - h["x0"]) / h["step"]], order=1, mode="nearest")


Y = sample(H, gx, gz)
sl = np.hypot(sample(H, gx + 1, gz) - sample(H, gx - 1, gz), sample(H, gx, gz + 1) - sample(H, gx, gz - 1)) / 2

cl = json.load(open(os.path.join(EXP, "centerline.json"))); S = cl["samples"]
P = np.array([s["p"] for s in S]); T = np.array([s["t"] for s in S])
wall = np.array([s["wall"] for s in S]); scenic = np.array([s["scenic"] for s in S])
bridge = np.array([s["bridge"] for s in S]) ; shed = np.array([s["shed"] for s in S])
d, k = spatial.cKDTree(P[:, [0, 2]]).query(np.c_[gx.ravel(), gz.ravel()])
d, k = d.reshape(gx.shape), k.reshape(gx.shape)
lat = (gx - P[k, 0]) * T[k, 1] - (gz - P[k, 2]) * T[k, 0]
side = np.where(lat >= 0, 0, 1)

# moisture: hollows (terrain below its 24 m neighbourhood) and gentle ground collect water
hollow = ndimage.gaussian_filter(Y, 24) - ndimage.gaussian_filter(Y, 2)
moist = np.clip(0.45 + hollow / 8.0 - 0.25 * np.clip(sl - 0.5, 0, 1), 0, 1)

rg = json.load(open(os.path.join(EXP, "region.json")))
R = np.array([[c == "1" for c in r] for r in rg["rows"]])
ix = np.floor((gx - rg["x0"]) / rg["cell"]).astype(int); iz = np.floor((gz - rg["z0"]) / rg["cell"]).astype(int)
region = (ix >= 0) & (iz >= 0) & (ix < R.shape[1]) & (iz < R.shape[0]) & R[iz.clip(0, R.shape[0] - 1), ix.clip(0, R.shape[1] - 1)]
region = ndimage.binary_erosion(region, iterations=2)


def pad(p, hl, hw):
    a = (gx - p["cx"]) * p["ux"] + (gz - p["cz"]) * p["uz"]; b = -(gx - p["cx"]) * p["uz"] + (gz - p["cz"]) * p["ux"]
    return (np.abs(a) < hl) & (np.abs(b) < hw)


blocked = pad(cl["plaza"], cl["plaza"]["length"] / 2 + 1.5, cl["plaza"]["half_width"] + 1.5)
if cl.get("layby"): blocked |= pad(cl["layby"], cl["layby"]["half_length"] + 1.0, cl["layby"]["half_width"] + 1.0)
for p in cl.get("houses", []):                                  # Phase 10: the yards, and the water
    blocked |= pad(dict(cx=p["x"], cz=p["z"], ux=p["fz"], uz=-p["fx"]), p["hl"] + 0.5, p["hw"] + 0.5)
by = cl["bay"]["y"] + 0.9 if cl.get("bay") else -1e9
bu = cl["bay"]; bdx, bdz = gx - bu["cx"], gz - bu["cz"]; ba, bb = bdx * bu["ux"] + bdz * bu["uz"], -bdx * bu["uz"] + bdz * bu["ux"]
blocked |= (Y < by) & (np.abs(ba) < 235 + .22 * np.maximum(bb, 0)) & (bb > -195)
sea = np.array([s["sea"] for s in S]); blocked |= ndimage.maximum_filter1d(sea, 21)[k] & (d < 12.0)         # the bridge and its ends stay clear
blocked |= (wall[k, side] > 0) & (d < 8.5)                      # wall faces and their foot
blocked |= (bridge[k] | shed[k]) & (d < 7.0)
ground = region & ~blocked & (gz < -56) & (d > 4.55)
va = (gx - 205.0) * -0.136 + (gz + 497.0) * 0.991; vb = -(gx - 205.0) * 0.991 + (gz + 497.0) * -0.136
valley = np.clip((va - 10) / 25, 0, 1) * (va < 320) * np.exp(-(vb / (28.0 + 0.12 * np.maximum(va, 0))) ** 2)
view = scenic[k] & (Y < P[k, 1] + 1.0) & (d < 140)              # the look-out stays open downhill
tall = ground & (valley < 0.4) & ~view & (gz < -62) & (d > 6.3)
u8 = lambda a: (np.clip(a, 0, 1) * 255 + .5).astype(np.uint8)
Image.fromarray(np.dstack([u8(d / 127.5), u8(sl / 2), u8(moist), u8(ground)]), "RGBA").save(os.path.join(OUT, "site.png"))
Image.fromarray(np.dstack([u8(tall), u8(valley), u8((Y > P[k, 1] + .3).astype(float)), np.full_like(u8(valley), 255)]), "RGBA").save(os.path.join(OUT, "site2.png"))
json.dump(dict(x0=X0, z0=Z0, width=W, depth=D, route=[[round(float(p[0]), 2), round(float(p[2]), 2)] for p in P[::4]]), open(os.path.join(OUT, "site.json"), "w"))
print("ground %.0f m2, tall %.0f m2, mean moisture %.2f" % (ground.sum(), tall.sum(), moist[ground].mean()))
