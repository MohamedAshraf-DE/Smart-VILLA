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
PH_HDRIS = [
    ("meadow_2", "4k"),                          # Phase 2 living-room prototype
    # Phase 3 time-of-day cycle: one location (Qwantani, South Africa), "puresky"
    # versions (ground removed -> no photographed horizon behind the modelled garden)
    ("qwantani_afternoon_puresky", "4k"),        # day
    ("qwantani_sunset_puresky", "4k"),           # sunset
    ("qwantani_dusk_2_puresky", "4k"),           # blue hour
    ("qwantani_night_puresky", "4k"),            # night
    # Phase 8: overcast / rain light for the mountain road
    ("kloofendal_overcast_puresky", "4k"),
    ("overcast_soil_puresky", "4k"),
]
PH_TEXTURES = [
    # id, resolution, maps wanted (Poly Haven map keys)
    ("laminate_floor_02", "2k", ["Diffuse", "nor_gl", "Rough", "AO"]),
    ("concrete_slab_wall", "2k", ["Diffuse", "nor_gl", "Rough"]),
    ("plaster_grey_04", "2k", ["Diffuse", "nor_gl", "Rough"]),
    ("walnut_veneer", "2k", ["Diffuse", "nor_gl", "Rough"]),
    ("leafy_grass", "2k", ["Diffuse", "nor_gl", "Rough", "AO"]),
    # Phase 3 villa
    ("oak_veneer_01", "2k", ["Diffuse", "nor_gl", "Rough"]),        # slat walls, coffer, stair, millwork
    ("herringbone_parquet", "2k", ["Diffuse", "nor_gl", "Rough"]),  # bedroom floors
    ("japanese_cedar_planks", "2k", ["Diffuse", "nor_gl", "Rough"]),  # exterior timber cladding
    ("white_plaster_02", "2k", ["Diffuse", "nor_gl", "Rough"]),     # exterior render
    ("marble_01", "2k", ["Diffuse", "nor_gl", "Rough"]),            # fireplace, island, vanity tops
    ("marble_tiles", "2k", ["Diffuse", "nor_gl", "Rough"]),         # bathroom floors
    ("long_white_tiles", "2k", ["Diffuse", "nor_gl", "Rough"]),     # shower walls
    ("marble_mosaic_tiles", "2k", ["Diffuse", "nor_gl", "Rough"]),  # pool shell (tinted)
    ("clean_pebbles", "2k", ["Diffuse", "nor_gl", "Rough"]),        # planting-bed mulch
    ("brushed_concrete", "2k", ["Diffuse", "nor_gl", "Rough"]),     # driveway, garage
    ("wool_boucle", "2k", ["Diffuse", "nor_gl", "Rough"]),          # sofas
    ("rough_linen", "2k", ["Diffuse", "nor_gl", "Rough"]),          # beds, cushions
    ("velour_velvet", "2k", ["Diffuse", "nor_gl", "Rough"]),        # accent chairs, headboards
    ("leather_white", "2k", ["Diffuse", "nor_gl", "Rough"]),        # dining chairs, stools
    ("poly_wool_herringbone", "2k", ["Diffuse", "nor_gl", "Rough"]),  # rugs
    # Phase 8: the mountain road (asphalt scans with height for puddles), verges, walls, bark
    ("asphalt_01", "4k", ["Diffuse", "nor_gl", "Rough", "Displacement"]),
    ("asphalt_02", "2k", ["Diffuse", "nor_gl", "Rough", "Displacement"]),
    # Phase 8.3: 30 m aerial scan of weathered asphalt (cracks, sealant, tyre marks): the road's
    # macro layer. Found through BlenderKit (asset b03af8df-ff8d-444a-b0f1-e957ec9bc420, CC0).
    ("aerial_asphalt_01", "4k", ["Diffuse", "Rough"]),
    ("tarred_gravel", "2k", ["Diffuse", "nor_gl", "Rough", "Displacement"]),
    ("forest_floor", "2k", ["Diffuse", "nor_gl", "Rough", "Displacement"]),
    ("leaves_forest_ground", "2k", ["Diffuse", "nor_gl", "Rough", "Displacement"]),
    ("forest_leaves_04", "2k", ["Diffuse", "nor_gl", "Rough", "Displacement"]),
    ("brown_mud_leaves_01", "2k", ["Diffuse", "nor_gl", "Rough", "Displacement"]),
    ("forest_ground_04", "2k", ["Diffuse", "nor_gl", "Rough", "Displacement"]),
    ("concrete_wall_008", "2k", ["Diffuse", "nor_gl", "Rough"]),
    ("concrete_moss", "2k", ["Diffuse", "nor_gl", "Rough"]),
    ("mossy_rock", "2k", ["Diffuse", "nor_gl", "Rough"]),
    ("japanese_cedar_bark", "2k", ["Diffuse", "nor_gl", "Rough"]),
    ("trident_maple_bark", "2k", ["Diffuse", "nor_gl", "Rough"]),
    # Phase 9: layered forest terrain (with height maps for height-blended transitions)
    ("forrest_ground_01", "2k", ["Diffuse", "nor_gl", "Rough", "Displacement"]),   # mossy grass with twigs
    ("rocks_ground_08", "2k", ["Diffuse", "nor_gl", "Rough", "Displacement"]),     # stony soil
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
    # Phase 3 villa: landscape + decor (modern / neutral pieces only)
    ("island_tree_01", "2k"),          # olive-like specimen trees
    ("island_tree_02", "2k"),
    ("tree_small_02", "2k"),
    ("potted_plant_04", "2k"),         # aloe in a white bowl (terrace)
    ("ceramic_vase_03", "2k"),         # tall white planter (topiary)
    ("boulder_01", "2k"),
    ("standing_picture_frame_02", "1k"),
    ("wooden_bowl_01", "1k"),
    # Phase 8: forest understorey and roadside
    ("fern_02", "2k"),
    ("shrub_03", "2k"),
    ("shrub_04", "2k"),
    ("nettle_plant", "2k"),
    ("weed_plant_02", "2k"),
    ("rock_moss_set_01", "2k"),
    ("rock_moss_set_02", "2k"),
    ("tree_stump_01", "2k"),
    ("dead_tree_trunk", "2k"),
    ("root_cluster_01", "2k"),
    ("modular_electricity_poles", "2k"),
    # Phase 9: photoscanned forest (prepared by world/scripts/p9)
    ("fir_tree_01", "2k"),             # three scanned firs, 13-19 m
    ("fir_sapling_medium", "2k"),
    ("pine_tree_01", "2k"),            # three scanned pines, 12-17 m (950 MB of geometry, reduced offline)
    ("pine_sapling_medium", "2k"),
    ("celandine_01", "2k"),            # leafy ground cover of the verges
    ("periwinkle_plant", "2k"),
    ("grass_medium_01", "2k"),
    ("grass_medium_02", "2k"),
    ("shrub_02", "2k"),
]
# Extra single maps needed by the Blender preparation step (e.g. leaf alpha that the
# JPEG-based glTF package cannot carry in its base-colour image).
PH_EXTRA_MAPS = [("jacaranda_tree", "leaves_alpha", "2k", "models/jacaranda_tree/textures")] + [
    # Phase 9: the glTF packages carry JPEG base colours without the cut-out
    (i, k, "2k", "models/%s/textures" % i) for i, k in (
        ("fir_tree_01", "twig_alpha"), ("fir_sapling_medium", "twigs_alpha"), ("pine_tree_01", "twig_alpha"),
        ("pine_sapling_medium", "twig_alpha"), ("celandine_01", "Alpha"), ("periwinkle_plant", "opacity"),
        ("grass_medium_01", "Alpha"), ("grass_medium_02", "Alpha"))]
ACG_TEXTURES = [
    # id, maps wanted (ambientCG file suffixes)
    ("Marble016", ["Color", "NormalGL", "Roughness"]),
    ("Marble012", ["Color", "NormalGL", "Roughness"]),
    ("Carpet014", ["Color", "NormalGL", "Roughness", "AmbientOcclusion"]),
    ("Travertine009", ["Color", "NormalGL", "Roughness"]),
]
KHRONOS_MODELS = [
    {
        "id": "CarConcept",
        "url": "https://raw.githubusercontent.com/KhronosGroup/glTF-Sample-Assets/main/Models/CarConcept/glTF-Binary/CarConcept.glb",
        "page": "https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/CarConcept",
        "author": "(c) 2024 Darmstadt Graphics Group GmbH, Eric Chadwick; based on a CC0 model by Unity Fan",
        "license": "CC-BY-4.0",
        "license_url": "https://creativecommons.org/licenses/by/4.0/legalcode",
    },
    {
        "id": "GlassVaseFlowers",
        "url": "https://raw.githubusercontent.com/KhronosGroup/glTF-Sample-Assets/main/Models/GlassVaseFlowers/glTF-Binary/GlassVaseFlowers.glb",
        "page": "https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/GlassVaseFlowers",
        "author": "Eric Chadwick; owner Wayfair, LLC",
        "license": "CC-BY-4.0",
        "license_url": "https://creativecommons.org/licenses/by/4.0/legalcode",
    },
    {
        "id": "GlamVelvetSofa", "modifications": "material colour override at load time (Phase 2: warm greige velvet instead of the navy sheen variant)",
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
    print("  get ", os.path.basename(path), flush=True)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=120) as r, open(path + ".part", "wb") as f:
        while chunk := r.read(1 << 20):   # streamed: the scanned trees are up to 950 MB
            f.write(chunk)
    if size is not None and os.path.getsize(path + ".part") != size:
        raise IOError("incomplete download: " + path)
    os.replace(path + ".part", path)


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
                             modifications=k.get("modifications", "none (placed, rotated and scaled at load time only)")))

    path = os.path.join(assets, "asset_manifest.json")
    old = []
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            old = json.load(f)
    bk_root = os.path.join(assets, "downloads", "blenderkit")
    if os.path.isdir(bk_root):
        for d in sorted(os.listdir(bk_root)):
            mp = os.path.join(bk_root, d, "meta.json")
            if os.path.exists(mp):
                m = json.load(open(mp, encoding="utf-8"))
                lic = {"royalty_free": "BlenderKit Royalty Free", "cc_zero": "CC0-1.0"}.get(m["license"], m["license"])
                manifest.append(dict(id=m["id"], name=m["name"], type="model", source="BlenderKit", url=m["url"],
                                     author=m["author"], license=lic, files=[m["file"].replace("assets/", "", 1)],
                                     modifications="prepared in Blender: see assets/asset_recipes.json"))
    old_by_id = {e["id"]: e for e in old}
    for e in manifest:   # downloaded entries: keep a previously documented modification note
        prev = old_by_id.get(e["id"])
        if prev and prev.get("modifications") and not prev["modifications"].startswith("none"):
            e["modifications"] = prev["modifications"]
        for k in ("derived_files", "notes"):
            if prev and k in prev:
                e[k] = prev[k]
    ids = {e["id"] for e in manifest}
    # authored / derived assets; BlenderKit entries only while their download folder exists
    manifest += [e for e in old if e["id"] not in ids and e.get("source") != "BlenderKit"]
    with open(path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
    print("wrote asset_manifest.json with", len(manifest), "entries")


if __name__ == "__main__":
    main(os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "."))
