"""Artwork and PBR maps of the old town sign (Phase 9): py -3.12 -I world/scripts/p9/sign_textures.py

Original artwork: lettering set with an installed serif font and rasterised, all wear generated here.
Writes assets/textures/p9_sign/{front_d.png,front_n.png,front_arm.png}; the board is 3.6 m x 2.15 m (world/scripts/p9/build_sign.py).
"""
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy import ndimage
ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
OUT = os.path.join(ROOT, "assets", "textures", "p9_sign"); os.makedirs(OUT, exist_ok=True)
WM, HM, SIDE = 3.6, 2.15, 1.72                       # board (m); SIDE = height of the straight sides
W, H = 2048, 1224; PX = W / WM                       # ~1.8 mm a texel
rng = np.random.default_rng(1999)
yy, xx = np.mgrid[0:H, 0:W].astype(np.float32); X = xx / PX - WM / 2; Y = HM - yy / PX


def fld(sx, sy=None):
    f = ndimage.gaussian_filter(rng.standard_normal((H, W)).astype(np.float32), (sy or sx, sx), mode="wrap"); return f / f.std()


def ss(a, b, v):
    t = np.clip((v - a) / (b - a), 0, 1); return t * t * (3 - 2 * t)


R = ((WM / 2) ** 2 + (HM - SIDE) ** 2) / (2 * (HM - SIDE))                     # the arched top
top = np.sqrt(np.maximum(R * R - X * X, 0)) - (R - HM)
edge = np.minimum.reduce([X + WM / 2, WM / 2 - X, Y, top - Y])                 # distance to the rim (m)

# ---- lettering (drawn at 2x, then reduced)
def font(px): return ImageFont.truetype("C:/Windows/Fonts/pala.ttf", px)


art = Image.new("L", (W * 2, H * 2), 0); d = ImageDraw.Draw(art)
f = font(int(0.645 * PX * 2)); t = "Silent Hill"; w = d.textlength(t, font=f); d.text((W - w / 2, (HM - 0.52) * PX * 2), t, font=f, fill=255, anchor="ls")
f = font(int(0.385 * PX * 2)); t = "Welcome to"; total = d.textlength(t, font=f); rad = 3.1 * PX * 2; cx, cy = W, (HM - 1.33) * PX * 2 + rad; run = -total / 2
for i, ch in enumerate(t):
    adv = d.textlength(t[:i + 1], font=f) - d.textlength(t[:i], font=f) - (0.035 * PX * 2 if ch == "W" else 0); an = (run + adv / 2) / rad; run += adv
    if ch == " ": continue
    g = Image.new("L", (600, 600), 0); ImageDraw.Draw(g).text((300, 400), ch, font=f, fill=255, anchor="ms")
    g = g.rotate(-np.degrees(an), center=(300, 400), resample=Image.BICUBIC)
    art.paste(255, (int(cx + rad * np.sin(an)) - 300, int(cy - rad * np.cos(an)) - 400), g)
letters = np.asarray(art.resize((W, H), Image.LANCZOS), np.float32) / 255
line = ss(0.095, 0.100, edge) * (1 - ss(0.122, 0.127, edge))                    # thin border, set in from the rim
paint = np.maximum(letters, line)

# ---- wear
broad, mid, fine = fld(90), fld(22), fld(3)
runs_ = fld(3.5, 120) * 0.6 + fld(9, 200) * 0.6                                   # water tracks down the board
chips = ss(1.75, 1.95, fld(5) * 0.75 + fld(1.6) * 0.55 + broad * 0.35 + 0.9 * (1 - ss(0.0, 0.07, edge)))
thin = ss(1.0, 1.9, fld(2.2) * 0.7 + mid * 0.6 + runs_ * 0.35)                    # letters worn through to the green
paint_w = paint * (1 - 0.75 * thin) * (1 - chips)
rim = 1 - ss(0.01, 0.16, edge + 0.025 * mid + 0.012 * fine)                      # the dark, grimy rim
grime = np.clip(0.30 + 0.20 * broad + 0.18 * mid + 0.22 * runs_, 0, 1) * (0.45 + 0.55 * ss(0.4, 2.0, Y))
algae = ss(0.25, 1.2, 0.8 * mid + 0.5 * broad + 1.3 * (1 - ss(0.0, 0.5, Y)) - 0.3)
scr = np.zeros((H, W), np.float32); im = Image.new("L", (W, H), 0); ds = ImageDraw.Draw(im)
for _ in range(90):
    x0, y0, a, l = rng.random() * W, rng.random() * H, rng.normal(0.4, 0.8), rng.exponential(60) + 12
    ds.line((x0, y0, x0 + np.cos(a) * l, y0 + np.sin(a) * l), fill=int(rng.integers(70, 220)), width=1)
scr = np.asarray(im, np.float32) / 255
bolts = np.zeros((H, W), np.float32); rust = np.zeros((H, W), np.float32)
for bx, by in [(-1.69, 0.11), (1.69, 0.11), (-1.69, SIDE - 0.06), (1.69, SIDE - 0.06), (-1.15, 0.055), (1.15, 0.055), (-1.15, 1.93), (1.15, 1.93)]:
    r = np.hypot(X - bx, Y - by); bolts = np.maximum(bolts, 1 - ss(0.013, 0.016, r))
    down = np.clip((by - Y) / 0.55, 0, 1); trail = np.where(Y < by, np.exp(-((X - bx) / (0.012 + 0.03 * down)) ** 2) * (1 - down) ** 1.5, 0)
    rust = np.maximum(rust, np.maximum(1 - ss(0.014, 0.05, r + 0.006 * fine), trail * np.clip(0.75 + 0.25 * mid, 0, 1)))
rust = np.clip(np.maximum(rust, chips * 0.9 * ss(-0.4, 0.5, mid + 1.2 * rim)), 0, 1)

# ---- maps (linear albedo -> sRGB)
L = lambda *c: np.array(c, np.float32)[None, None]
mix = lambda a, b, k: a + (b - a) * np.clip(k, 0, 1)[..., None]
c = np.broadcast_to(L(0.013, 0.078, 0.040), (H, W, 3)) * (1 + 0.10 * broad + 0.05 * fine)[..., None]
c = mix(c, L(0.060, 0.120, 0.082), 0.35 * ss(-0.5, 1.6, broad + 0.5 * runs_))                # chalked, faded paint
c = mix(c, L(0.60, 0.49, 0.165) * (1 + 0.08 * mid)[..., None], paint_w)
c = mix(c, L(0.018, 0.020, 0.014), 0.62 * grime * (1 - 0.45 * paint_w))
c = mix(c, L(0.030, 0.042, 0.014), 0.40 * algae)
c = mix(c, L(0.006, 0.010, 0.007), 0.90 * rim)
c = mix(c, L(0.16, 0.16, 0.15), 0.40 * scr); c = mix(c, L(0.085, 0.034, 0.014) * (1 + 0.3 * fine)[..., None], 0.85 * rust); c = mix(c, L(0.07, 0.055, 0.045), bolts)
srgb = np.where(c <= 0.0031308, c * 12.92, 1.055 * np.maximum(c, 1e-5) ** (1 / 2.4) - 0.055)
Image.fromarray((np.clip(srgb, 0, 1) * 255 + 0.5).astype(np.uint8)).save(os.path.join(OUT, "front_d.png"))
h = 5.0 * ndimage.gaussian_filter(letters, 1.6) + 2.5 * ndimage.gaussian_filter(line, 1.2)     # raised letters (mm)
h += -0.35 * ndimage.gaussian_filter(chips, 0.8) + 0.25 * rust * fine - 0.2 * scr + 5 * ndimage.gaussian_filter(bolts, 1) + 0.5 * broad + 0.04 * fine
gy, gx = np.gradient(h / 1000 * PX); n = np.dstack([-gx, gy, np.ones_like(h)]); n /= np.linalg.norm(n, axis=2, keepdims=True)
Image.fromarray(((n * 0.5 + 0.5) * 255 + 0.5).astype(np.uint8)).save(os.path.join(OUT, "front_n.png"))
rough = np.clip(0.80 + 0.10 * grime + 0.06 * broad + 0.04 * fine + 0.25 * rim + 0.35 * rust + 0.08 * algae - 0.05 * paint_w, 0.6, 0.98)
ao = np.clip(1 - 0.35 * np.clip(ndimage.gaussian_filter(paint, 5) - paint, 0, 1), 0, 1)
Image.fromarray((np.dstack([ao, rough, np.zeros_like(ao)]) * 255).astype(np.uint8)).save(os.path.join(OUT, "front_arm.png"))
print("sign textures", W, H)
