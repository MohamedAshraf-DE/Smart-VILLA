"""Shaded relief + 5 m contours of a height grid (and optional road centreline) for route design.
  py -3.12 -I world/scripts/relief_map.py <heights.f32> <out.png> [centerline.json]
"""
import json, sys
import numpy as np
from PIL import Image, ImageDraw

src, out = sys.argv[1], sys.argv[2]
hdr = json.load(open(src + ".json"))
nx, nz, x0, z0, st = hdr["nx"], hdr["nz"], hdr["x0"], hdr["z0"], hdr["step"]
h = np.fromfile(src, dtype=np.float32).reshape(nz, nx)
gx, gz = np.gradient(h, st)
light = np.array([-0.6, 0.6, 0.5]); light /= np.linalg.norm(light)
n = np.dstack([-gx, -gz, np.ones_like(h)]); n /= np.linalg.norm(n, axis=2, keepdims=True)
shade = np.clip(n @ light, 0, 1)
t = np.clip((h + 20) / 90.0, 0, 1)
rgb = np.dstack([0.35 + 0.5 * t, 0.55 + 0.3 * t, 0.35 + 0.35 * t]) * (0.35 + 0.65 * shade[..., None])
rgb[h < -18] = [0.2, 0.35, 0.6]
c = (np.floor(h / 5.0) != np.floor(np.roll(h, 1, 0) / 5.0)) | (np.floor(h / 5.0) != np.floor(np.roll(h, 1, 1) / 5.0))
rgb[c] *= 0.55
img = Image.fromarray((np.clip(rgb, 0, 1) * 255).astype(np.uint8)).resize((nx * 2, nz * 2), Image.NEAREST)
d = ImageDraw.Draw(img)
px = lambda x, z: ((x - x0) / st * 2, (z - z0) / st * 2)
for v in range(int(x0), int(x0 + nx * st), 100):
    d.line([px(v, z0), px(v, z0 + nz * st)], fill=(255, 255, 255), width=1); d.text(px(v + 2, z0 + 4), str(v), fill=(255, 255, 0))
for v in range(int(z0), int(z0 + nz * st), 100):
    d.line([px(x0, v), px(x0 + nx * st, v)], fill=(255, 255, 255), width=1); d.text(px(x0 + 4, v + 2), str(v), fill=(255, 255, 0))
for v in range(-20, 120, 10):   # height labels on a sparse lattice
    pass
for zz in range(int(z0) + 50, int(z0 + nz * st), 100):
    for xx in range(int(x0) + 50, int(x0 + nx * st), 100):
        i, j = int((xx - x0) / st), int((zz - z0) / st)
        d.text(px(xx, zz), "%.0f" % h[j, i], fill=(0, 0, 0))
d.rectangle([px(-23.5, -38), px(23.5, 35.5)], outline=(255, 0, 0))
if len(sys.argv) > 3:
    cl = json.load(open(sys.argv[3]))["points"]
    d.line([px(p[0], p[2]) for p in cl], fill=(255, 40, 40), width=3)
img.save(out)
print("saved", out, h.min(), h.max())
