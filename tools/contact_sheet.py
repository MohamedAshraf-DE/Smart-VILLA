"""Contact sheet of captures:  py -3.12 -I tools/contact_sheet.py out.jpg cols width img1 img2 ... (or a directory)"""
import os, sys
from PIL import Image, ImageDraw
out, cols, w = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
fs = []
for a in sys.argv[4:]:
    fs += sorted(os.path.join(a, f) for f in os.listdir(a) if f.endswith((".png", ".jpg"))) if os.path.isdir(a) else [a]
ims = []
for f in fs:
    im = Image.open(f).convert("RGB"); im = im.resize((w, round(w * im.height / im.width)), Image.LANCZOS)
    ImageDraw.Draw(im).text((8, 6), os.path.basename(os.path.dirname(f)) + "/" + os.path.basename(f), fill=(255, 255, 0))
    ims.append(im)
h = max(i.height for i in ims); rows = -(-len(ims) // cols)
S = Image.new("RGB", (cols * w, rows * h))
for k, im in enumerate(ims): S.paste(im, (k % cols * w, k // cols * h))
S.save(out, quality=92)
