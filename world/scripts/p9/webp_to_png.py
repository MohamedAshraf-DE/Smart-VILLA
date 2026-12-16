"""glTF files that use WebP textures -> PNG (the engine and Assimp read PNG / JPEG): py -3.12 -I webp_to_png.py file.gltf ..."""
import json, os, sys
from PIL import Image
for f in sys.argv[1:]:
    g = json.load(open(f)); d = os.path.dirname(f)
    for im in g.get("images", []):
        if not im["uri"].lower().endswith(".webp"): continue
        p = os.path.join(d, im["uri"].replace("%20", " ")); q = p[:-5].replace(" ", "_") + ".png"; i = Image.open(p); i.load(); i.save(q); os.remove(p)
        im["uri"] = os.path.relpath(q, d).replace(os.sep, "/"); im["mimeType"] = "image/png"
    for t in g.get("textures", []):
        x = t.pop("extensions", {}).get("EXT_texture_webp")
        if x: t["source"] = x["source"]
    for k in ("extensionsUsed", "extensionsRequired"):
        if k in g: g[k] = [e for e in g[k] if e != "EXT_texture_webp"]
    json.dump(g, open(f, "w"))
    print(os.path.basename(f), [(m["name"], m.get("alphaMode")) for m in g["materials"]])
