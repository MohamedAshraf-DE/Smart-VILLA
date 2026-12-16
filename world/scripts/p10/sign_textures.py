"""Faces of the road signs, shop curtain and lantern (Phase 10): py -3.12 -I world/scripts/p10/sign_textures.py
Original artwork after the standard Japanese road sign shapes -> assets/textures/p10/signs_d.png, 4 x 4 cells of 512 px."""
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy import ndimage
ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
OUT = os.path.join(ROOT, "assets", "textures", "p10"); os.makedirs(OUT, exist_ok=True)
N, C, SS = 2048, 512, 2
im = Image.new("RGB", (N * SS, N * SS), (90, 92, 90)); d = ImageDraw.Draw(im)
YEL, BLK, RED, BLU, WHT, GRN = (236, 176, 22), (22, 22, 22), (176, 26, 24), (18, 62, 140), (232, 232, 224), (10, 88, 60)


def font(px, b=True): return ImageFont.truetype("C:/Windows/Fonts/YuGothB.ttc" if b else "C:/Windows/Fonts/YuGothM.ttc", int(px * SS))
def P(cell, pts): x, y = cell % 4 * C, cell // 4 * C; return [((x + a) * SS, (y + b) * SS) for a, b in pts]
def rect(cell, a, b, e, f, col): d.rectangle(P(cell, [(a, b), (e, f)]), fill=col)
def text(cell, x, y, s, px, col, anchor="mm"): d.text(P(cell, [(x, y)])[0], s, font=font(px), fill=col, anchor=anchor)


def diamond(cell):
    rect(cell, 0, 0, 512, 512, YEL)
    d.line(P(cell, [(256, 34), (478, 256), (256, 478), (34, 256), (256, 34), (478, 256)]), fill=BLK, width=13 * SS, joint="curve")


def arrow_curve(cell, s):
    diamond(cell); m = lambda p: [(256 + s * (a - 256), b) for a, b in p]
    d.line(P(cell, m([(222, 372), (222, 300), (232, 262), (256, 234), (290, 214)])), fill=BLK, width=38 * SS, joint="curve")
    d.polygon(P(cell, m([(268, 156), (368, 182), (296, 262)])), fill=BLK)


arrow_curve(0, 1); arrow_curve(1, -1)
for cell, s in ((2, -1), (3, 1)):                                    # chevron board
    rect(cell, 0, 0, 512, 512, YEL); m = lambda p: [(256 + s * (a - 256), b) for a, b in p]
    d.polygon(P(cell, m([(120, 40), (260, 40), (420, 256), (260, 472), (120, 472), (280, 256)])), fill=BLK)
diamond(4)                                                            # slippery road
d.rounded_rectangle(P(4, [(196, 150), (316, 218)]), 18 * SS, fill=BLK); d.rectangle(P(4, [(178, 196), (334, 250)]), fill=BLK)
for x in (196, 296): d.rectangle(P(4, [(x, 246), (x + 22, 272)]), fill=BLK)
for x0 in (206, 290):
    d.line(P(4, [(x0 + 26 * np.sin(t * 6.3), 284 + t * 106) for t in np.linspace(0, 1, 30)]), fill=BLK, width=15 * SS, joint="curve")
rect(5, 0, 0, 512, 512, WHT); d.ellipse(P(5, [(6, 6), (506, 506)]), fill=RED); d.ellipse(P(5, [(64, 64), (448, 448)]), fill=WHT); text(5, 256, 262, "40", 262, BLU)
rect(6, 0, 0, 1024, 512, BLU); d.rounded_rectangle(P(6, [(16, 16), (1008, 496)]), 26 * SS, outline=WHT, width=9 * SS)      # direction board, cells 6-7
text(6, 610, 128, "紅葉の里", 122, WHT); text(6, 610, 222, "Momiji no Sato", 52, WHT); text(6, 600, 346, "霧ノ浦大橋", 104, WHT); text(6, 600, 432, "Kirinoura Bridge", 50, WHT)
d.rectangle(P(6, [(150, 170), (196, 430)]), fill=WHT); d.polygon(P(6, [(173, 66), (270, 190), (76, 190)]), fill=WHT)
rect(8, 0, 0, 512, 1024, (58, 46, 36))                                  # bridge name, cells 8 + 12 (upright)
for i, ch in enumerate("霧ノ浦大橋"): text(8, 256, 118 + i * 196, ch, 176, (214, 206, 186))
rect(9, 0, 0, 512, 512, (24, 34, 58))                                   # shop curtain
text(9, 256, 250, "茶屋", 190, (206, 204, 192))
for x in (128, 256, 384): d.rectangle(P(9, [(x - 2, 60), (x + 2, 512)]), fill=(8, 10, 18))
rect(10, 0, 0, 512, 512, (222, 196, 150)); text(10, 256, 170, "お", 150, (120, 20, 16)); text(10, 256, 350, "茶", 190, (120, 20, 16))      # lantern
for y in range(0, 512, 26): d.rectangle(P(10, [(0, y), (512, y + 3)]), fill=(150, 112, 70))
diamond(11); text(11, 256, 220, "動物", 100, BLK); text(11, 256, 320, "注意", 100, BLK)
a = np.asarray(im.resize((N, N), Image.LANCZOS), np.float32) / 255
rng = np.random.default_rng(10); f = lambda s, t=None: (lambda v: v / v.std())(ndimage.gaussian_filter(rng.standard_normal((N, N)).astype(np.float32), (t or s, s)))
fade = 1 - .08 * np.clip(f(60), -1, 2); grime = np.clip(f(26) * .5 + f(5) * .35 + f(4, 40) * .5 - .75, 0, 1)
a = a * fade[..., None]; a = a * (1 - .45 * grime[..., None]) + np.array([.13, .12, .08]) * .45 * grime[..., None]
chip = (f(3.2) * .6 + f(1.2) * .5 + f(30) * .5 > 2.35)[..., None]; a = np.where(chip, np.array([.30, .17, .09]), a)
Image.fromarray((np.clip(a, 0, 1) * 255 + .5).astype(np.uint8)).save(os.path.join(OUT, "signs_d.png")); print("signs", OUT)
