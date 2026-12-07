"""
fetch_assets.py - downloads the licensed assets used by the Smart Villa showcase
and writes assets/asset_manifest.json (source URL, author, license, files).

Sources (all free, permissively licensed):
  * Poly Haven  (https://polyhaven.com)   - CC0 1.0     - HDRIs, textures, models
  * ambientCG   (https://ambientcg.com)   - CC0 1.0     - textures
  * Khronos glTF-Sample-Assets            - CC-BY 4.0   - GlamVelvetSofa (Wayfair LLC)

Usage:  python -I tools/fetch_assets.py <project_root>
Re-running is safe: files that already exist with the expected size are skipped.
"""
import io
import json
import os
import sys
import urllib.request
import zipfile

UA = {"User-Agent": "SmartVillaAssetFetcher/1.0"}

# ---------------------------------------------------------------------------
# What we download. Resolution choices: 2k textures are plenty for room-scale
# surfaces with world-space tiling; 4k HDRI so the background seen through the
# windows is not blurry (4096 px / 360 deg = 11 px per degree).
# ---------------------------------------------------------------------------
PH_HDRIS = [("meadow_2", "4k")]
PH_TEXTURES = [
    # id, resolution, maps wanted (Poly Haven map keys)
    ("laminate_floor_02", "2k", ["Diffuse", "nor_gl", "Rough", "AO"]),
    ("concrete_slab_wall", "2k", ["Diffuse", "nor_gl", "Rough"]),
    ("plaster_grey_04", "2k", ["Diffuse", "nor_gl", "Rough"]),
    ("walnut_veneer", "2k", ["Diffuse", "nor_gl", "Rough"]),
    ("leafy_grass", "2k", ["Diffuse", "nor_gl", "Rough", "AO"]),
]
PH_MODELS = [
    ("mid_century_lounge_chair", "2k"),
    ("modern_arm_chair_01", "2k"),
    ("modern_coffee_table_01", "2k"),
    ("coffee_table_round_01", "1k"),
    ("modern_wooden_cabinet", "2k"),
    ("potted_plant_02", "2k"),
    ("ceramic_vase_01", "1k"),
    ("modern_ceiling_lamp_01", "1k"),
    ("jacaranda_tree", "2k"),
]
# Extra single maps needed by the Blender preparation step (e.g. leaf alpha that the
# JPEG-based glTF package cannot carry in its base-colour image).
PH_EXTRA_MAPS = [("jacaranda_tree", "leaves_alpha", "2k", "models/jacaranda_tree/textures")]
ACG_TEXTURES = [
    # id, maps wanted (ambientCG file suffixes)
    ("Marble016", ["Color", "NormalGL", "Roughness"]),
    ("Marble012", ["Color", "NormalGL", "Roughness"]),
    ("Carpet014", ["Color", "NormalGL", "Roughness", "AmbientOcclusion"]),
    ("Travertine009", ["Color", "NormalGL", "Roughness"]),
]
KHRONOS_MODELS = [
    {
        "id": "GlamVelvetSofa",
        "url": "https://raw.githubusercontent.com/KhronosGroup/glTF-Sample-Assets/main/Models/GlamVelvetSofa/glTF-Binary/GlamVelvetSofa.glb",
        "page": "https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/GlamVelvetSofa",
        "author": "Eric Chadwick; owner Wayfair, LLC (2021)",
        "license": "CC-BY-4.0",
        "license_url": "https://creativecommons.org/licenses/by/4.0/legalcode",
    }
]


def get(url):
    req = urllib.request.Request(url, headers=UA)
    with urllib.request.urlopen(req, timeout=120) as r:
        return r.read()


def get_json(url):
    return json.loads(get(url).decode("utf-8"))


def save(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def fetch_file(url, path, size=None):
    if os.path.exists(path) and (size is None or os.path.getsize(path) == size):
        print("  skip", os.path.basename(path))
        return
    print("  get ", os.path.basename(path))
    save(path, get(url))


def safe_join(root, rel):
    """Join and refuse paths that escape root (zip-slip / '..' protection)."""
    p = os.path.normpath(os.path.join(root, rel))
    if not p.startswith(os.path.normpath(root) + os.sep):
        raise ValueError("unsafe path in download: " + rel)
    return p


def ph_authors(asset_id):
    info = get_json("https://api.polyhaven.com/info/" + asset_id)
    return ", ".join(info.get("authors", {}).keys()), info.get("name", asset_id)


def main(root):
    assets = os.path.join(root, "assets")
    manifest = []

    for hid, res in PH_HDRIS:
        print("HDRI", hid)
        files = get_json("https://api.polyhaven.com/files/" + hid)
        e = files["hdri"][res]["hdr"]
        rel = "hdri/%s_%s.hdr" % (hid, res)
        fetch_file(e["url"], os.path.join(assets, rel), e["size"])
        authors, name = ph_authors(hid)
        manifest.append(dict(id=hid, name=name, type="hdri", source="Poly Haven",
                             url="https://polyhaven.com/a/" + hid, author=authors,
                             license="CC0-1.0", files=[rel], modifications="none"))

    for tid, res, maps in PH_TEXTURES:
        print("TEX ", tid)
        files = get_json("https://api.polyhaven.com/files/" + tid)
        rels = []
        for m in maps:
            e = files[m][res]["jpg"]
            rel = "textures/%s/%s_%s_%s.jpg" % (tid, tid, m.lower(), res)
            fetch_file(e["url"], os.path.join(assets, rel), e["size"])
            rels.append(rel)
        authors, name = ph_authors(tid)
        manifest.append(dict(id=tid, name=name, type="texture", source="Poly Haven",
                             url="https://polyhaven.com/a/" + tid, author=authors,
                             license="CC0-1.0", files=rels, modifications="none"))

    for mid, res in PH_MODELS:
        print("MDL ", mid)
        files = get_json("https://api.polyhaven.com/files/" + mid)
        g = files["gltf"][res]["gltf"]
        base = os.path.join(assets, "models", mid)
        rels = []
        gl_rel = "models/%s/%s.gltf" % (mid, mid)
        fetch_file(g["url"], os.path.join(assets, gl_rel), g["size"])
        rels.append(gl_rel)
        for inc_rel, inc in g.get("include", {}).items():
            p = safe_join(base, inc_rel)
            fetch_file(inc["url"], p, inc["size"])
            rels.append(os.path.relpath(p, assets).replace("\\", "/"))
        authors, name = ph_authors(mid)
        manifest.append(dict(id=mid, name=name, type="model", source="Poly Haven",
                             url="https://polyhaven.com/a/" + mid, author=authors,
                             license="CC0-1.0", files=rels, modifications="none (see docs/ASSETS.md for Blender steps)"))

    for mid, key, res, sub in PH_EXTRA_MAPS:
        print("MAP ", mid, key)
        files = get_json("https://api.polyhaven.com/files/" + mid)
        e = files[key][res]["jpg"]
        rel = "%s/%s_%s_%s.jpg" % (sub, mid, key, res)
        fetch_file(e["url"], os.path.join(assets, rel), e["size"])
        for entry in manifest:
            if entry["id"] == mid:
                entry["files"].append(rel)

    for aid, maps in ACG_TEXTURES:
        print("ACG ", aid)
        dest = os.path.join(assets, "textures", aid)
        wanted = [os.path.join(dest, "%s_2K-JPG_%s.jpg" % (aid, m)) for m in maps]
        if not all(os.path.exists(w) for w in wanted):
            data = get("https://ambientcg.com/get?file=%s_2K-JPG.zip" % aid)
            with zipfile.ZipFile(io.BytesIO(data)) as z:
                for n in z.namelist():
                    for m in maps:
                        if n.endswith("_%s.jpg" % m) and "/" not in n:
                            save(safe_join(dest, n), z.read(n))
        rels = [os.path.relpath(w, assets).replace("\\", "/") for w in wanted if os.path.exists(w)]
        manifest.append(dict(id=aid, name=aid, type="texture", source="ambientCG",
                             url="https://ambientcg.com/view?id=" + aid, author="Lennart Demes (ambientCG)",
                             license="CC0-1.0", files=rels, modifications="only the listed maps were kept"))

    for k in KHRONOS_MODELS:
        print("KHR ", k["id"])
        rel = "models/%s/%s.glb" % (k["id"], k["id"])
        fetch_file(k["url"], os.path.join(assets, rel))
        manifest.append(dict(id=k["id"], name=k["id"], type="model", source="Khronos glTF-Sample-Assets",
                             url=k["page"], author=k["author"], license=k["license"],
                             license_url=k["license_url"], files=[rel],
                             modifications="material colour override at load time (default variant)"))

    with open(os.path.join(assets, "asset_manifest.json"), "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
    print("wrote asset_manifest.json with", len(manifest), "entries")


if __name__ == "__main__":
    main(os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "."))
