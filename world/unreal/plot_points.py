"""Debug map of the PCG output: py -3.12 -I world/unreal/plot_points.py out.png"""
import os, sys
import numpy as np
from PIL import Image
P = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "export", "pcg")
site = np.asarray(Image.open(os.path.join(P, "site.png"))).astype(float)
img = np.dstack([40 + site[..., 2] * .25] * 3); img[site[..., 0] < 9] = 200
COL = dict(canopy=(30, 130, 50), edge=(230, 90, 40), shrub=(150, 170, 40), fern=(90, 230, 110), floor=(60, 90, 200), verge=(250, 240, 90), rock=(230, 230, 230), debris=(170, 110, 60))
for n, c in COL.items():
    f = os.path.join(P, n + ".f32")
    if not os.path.exists(f): continue
    a = np.fromfile(f, np.float32).reshape(-1, 8)
    if not len(a): print(n, 0); continue
    print("%-7s %7d  d %.1f..%.1f  slope max %.2f  yaw %.0f..%.0f  density %.2f..%.2f" % (n, len(a), a[:, 5].min(), a[:, 5].max(), a[:, 6].max(), a[:, 2].min(), a[:, 2].max(), a[:, 4].min(), a[:, 4].max()), np.percentile(a[:, 4], [10, 50, 90]).round(2))
    img[(a[:, 1] + 1400).astype(int).clip(0, 1359), (a[:, 0] + 280).astype(int).clip(0, 1019)] = c
Image.fromarray(img.clip(0, 255).astype(np.uint8)).save(sys.argv[1])
