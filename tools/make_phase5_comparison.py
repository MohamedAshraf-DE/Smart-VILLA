"""Phase 4 vs Phase 5 comparison sheets (deliverables/phase4_vs_phase5_*.png) from engine renders:

    screenshots/phase4_final/after_<name>.png  (Phase 4, kept from the Phase 4 build)
    screenshots/phase4/p5cmp_<name>.png        (Phase 5, same camera specs via --look)

usage: py -3 -I tools/make_phase5_comparison.py <project root>   (needs Pillow)
"""
import sys
from PIL import Image, ImageDraw, ImageFont
root = sys.argv[1]
pairs = [("garden_day", "Garden, afternoon"), ("car_day", "Driveway and car"), ("car_night", "Driveway at night"),
         ("pool_night", "Pool at night"), ("kitchen", "Kitchen (Phase 5: fridge open, hob on)"),
         ("bath", "Master bath (Phase 5: shower running)"), ("bedroom", "Master bedroom"), ("fireplace", "Fireplace")]
try:
    font = ImageFont.truetype("C:/Windows/Fonts/segoeui.ttf", 26); small = ImageFont.truetype("C:/Windows/Fonts/segoeui.ttf", 22)
except OSError:
    font = small = ImageFont.load_default()
def sheet(items, out):
    tw, th = 800, 450
    W, H = tw * 2 + 30, 60 + len(items) * (th + 50)
    img = Image.new("RGB", (W, H), (18, 19, 21)); d = ImageDraw.Draw(img)
    d.text((10, 14), "Phase 4 (left)  vs  Phase 5 (right) - identical cameras, real-time renders", font=font, fill=(235, 232, 225))
    y = 60
    for key, title in items:
        a = Image.open(f"{root}/screenshots/phase4_final/after_{key}.png").convert("RGB").resize((tw, th), Image.LANCZOS)
        b = Image.open(f"{root}/screenshots/phase4/p5cmp_{key}.png").convert("RGB").resize((tw, th), Image.LANCZOS)
        d.text((10, y + 6), title, font=small, fill=(200, 196, 188))
        img.paste(a, (10, y + 40)); img.paste(b, (20 + tw, y + 40))
        y += th + 50
    img.save(out); print("wrote", out)
sheet(pairs[:4], f"{root}/deliverables/phase4_vs_phase5_exterior.png")
sheet(pairs[4:], f"{root}/deliverables/phase4_vs_phase5_interior.png")
