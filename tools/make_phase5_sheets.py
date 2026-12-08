"""Phase 5 deliverable contact sheets (deliverables/phase5_*.png) from engine renders and --keytest frames.
usage: py -3 -I tools/make_phase5_sheets.py <project root>   (needs Pillow)"""
import os, sys
from PIL import Image, ImageDraw, ImageFont

root = sys.argv[1]
shots = os.path.join(root, "screenshots", "phase4")
font = ImageFont.truetype("C:/Windows/Fonts/segoeui.ttf", 22)
bold = ImageFont.truetype("C:/Windows/Fonts/segoeuib.ttf", 30)


def sheet(rows, out, title, w=620):
    h = int(w * 9 / 16)
    pad, lab, head = 10, 34, 56
    cols = max(len(r[1]) for r in rows)
    W = pad + cols * (w + pad)
    H = head + len(rows) * (h + lab + pad) + pad
    img = Image.new("RGB", (W, H), (18, 18, 20))
    d = ImageDraw.Draw(img)
    d.text((pad, 10), title, font=bold, fill=(235, 235, 235))
    y = head
    for section, cells in rows:
        for i, (path, caption) in enumerate(cells):
            x = pad + i * (w + pad)
            im = Image.open(path).convert("RGB")
            iw, ih = im.size   # centre-crop to 16:9
            th = int(iw * 9 / 16)
            if th < ih:
                im = im.crop((0, (ih - th) // 2, iw, (ih - th) // 2 + th))
            img.paste(im.resize((w, h), Image.LANCZOS), (x, y + lab))
            d.text((x, y + 4), f"{section}: {caption}" if i == 0 else caption, font=font, fill=(210, 210, 210))
        y += h + lab + pad
    img.save(out)
    print("wrote", out)


s = lambda n: os.path.join(shots, n + ".png")
k = lambda n: os.path.join(shots, "keytest", n + ".png")
sheet([
    ("Interior", [(s("p5_kitchen_open"), "fridge, pantry and drawers open"), (s("p5_kitchen_hob"), "hob and oven on"), (s("p5_shower"), "rain shower running")]),
    ("Exterior", [(s("p5_gate"), "boundary, vehicle and pedestrian gates"), (s("p5cmp_car_day"), "the drivable AMG GT 63"), (s("p5_estate_night"), "estate and street lights at night")]),
    ("Rooftop", [(s("p5_roof_terrace"), "dining and loungers"), (s("p5_roof_bar"), "pergola lounge and bar at sunset"), (s("p5_roof_bluehour"), "pergola LEDs at blue hour")]),
    ("Coast", [(s("p5_aerial_coast"), "coastline and loop road"), (s("p5_coast_roof_sunset"), "sunset from the roof"), (s("p5_roof_sea"), "sea view")]),
], os.path.join(root, "deliverables", "phase5_showcase.png"), "Smart Villa Phase 5: real-time engine renders (1080p, High)")

sheet([
    ("Doors", [(k("k30_master_door_closed"), "closed door blocks the player"), (k("k31_e_open"), "[E] opens it"), (k("k32_walk_in"), "walk through")]),
    ("Smart home", [(k("k34_u_panel"), "U: Smart Home panel"), (k("k35_panel_enter"), "Enter toggles a device"), (k("k33_inside"), "inside the master bedroom")]),
    ("Car", [(k("k40_at_car"), "walk to the car"), (k("k41_e_get_in"), "E: get in"), (k("k42_r_gate"), "R: remote opens the gate")]),
    ("Drive", [(k("k43_drive_1"), "W: drive out of the gate"), (k("k46_c_cockpit"), "C: driver's seat view"), (k("k50_e_get_out"), "stop, E: get out")]),
], os.path.join(root, "deliverables", "phase5_controls_keytest.png"), "Smart Villa Phase 5: scripted controls check (--keytest, Release)")
