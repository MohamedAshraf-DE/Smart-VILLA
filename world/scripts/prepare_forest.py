"""Phase 8 forest assets: real-time LODs and billboard impostors (Blender background script).

  blender -b --factory-startup --python world/scripts/prepare_forest.py -- <project_root> [ids...]

For every species below (sources stay untouched in assets/downloads or assets/models):
  * import, join, scale to the target height, base of the trunk at the origin
  * images larger than MAX_TEX are halved (4k Maxtree leaf atlases -> 2k)
  * per LOD: wood decimated (collapse), leaf cards thinned by whole islands (a card is never cut)
    and the survivors enlarged so the crown keeps its density; petioles dropped below LOD0
  * billboard: the tree rendered unlit (albedo + alpha) from the front and the side into one
    atlas; two crossed planes, each as two single-sided quads whose normals lean outwards and up
    (the crown reads as a volume under the sky light, no flipped back faces)
  * GLB (Y-up, textures embedded) -> assets/models/p8/<id>/<id>_lod<N>.glb, <id>_bb.glb
  * report -> assets/models/p8/forest_report.json (triangles per level, size)
"""
import bpy, bmesh, sys, os, json, math, random
from mathutils import Vector

argv = sys.argv[sys.argv.index("--") + 1:]
ROOT = argv[0]
ONLY = set(argv[1:])
BK = os.path.join(ROOT, "assets", "downloads", "blenderkit")
PH = os.path.join(ROOT, "assets", "models")
OUT = os.path.join(ROOT, "assets", "models", "p8")
MAX_TEX = 2048

# id: source, target height (m) or None (keep), LODs [(wood ratio, leaf keep, leaf grow)], billboard
TREE_LODS = [(1.0, 1.0, 1.0), (0.3, 0.45, 1.4), (0.08, 0.16, 2.1)]
MAPLE_LODS = [(0.05, 0.14, 1.55), (0.012, 0.04, 2.5), (0.004, 0.012, 3.8)]
SPECIES = {
    "sugi_a": (os.path.join(BK, "p8_cedar_e", "p8_cedar_e.glb"), 27.0, TREE_LODS, True),
    "sugi_b": (os.path.join(BK, "p8_cedar_f", "p8_cedar_f.glb"), 29.0, TREE_LODS, True),
    "sugi_c": (os.path.join(BK, "p8_cedar_g", "p8_cedar_g.glb"), 25.0, TREE_LODS, True),
    "conifer_young": (os.path.join(BK, "p8_cedar_b", "p8_cedar_b.glb"), 11.0, TREE_LODS, True),
    "maple_red": (os.path.join(BK, "p8_maple_red", "p8_maple_red.glb"), None, MAPLE_LODS, True),
    "maple_yellow": (os.path.join(BK, "p8_maple_yellow", "p8_maple_yellow.glb"), None, MAPLE_LODS, True),
    "maple_orange": (os.path.join(BK, "p8_maple_orange", "p8_maple_orange.glb"), None, MAPLE_LODS, True),
    "maple_orange2": (os.path.join(BK, "p8_maple_orange2", "p8_maple_orange2.glb"), None, MAPLE_LODS, True),
    # understorey (Poly Haven, CC0): one or two levels, no billboard
    # Phase 8.1: a third, light level for the understorey (thousands of plants within 30 m:
    # 10-30k triangle clumps a metre across were sub-pixel geometry and cost most of the frame)
    "fern": (os.path.join(PH, "fern_02", "fern_02.gltf"), None, [(1.0, 1.0, 1.0), (0.3, 0.35, 1.5), (0.1, 0.1, 2.4)], False),
    "shrub_a": (os.path.join(PH, "shrub_03", "shrub_03.gltf"), None, [(1.0, 1.0, 1.0), (0.25, 0.3, 1.6), (0.08, 0.08, 2.6)], False),
    "shrub_b": (os.path.join(PH, "shrub_04", "shrub_04.gltf"), None, [(1.0, 1.0, 1.0), (0.25, 0.3, 1.6), (0.08, 0.08, 2.6)], False),
    "nettle": (os.path.join(PH, "nettle_plant", "nettle_plant.gltf"), None, [(1.0, 1.0, 1.0), (0.3, 0.35, 1.5), (0.1, 0.08, 2.6)], False),
    "weed": (os.path.join(PH, "weed_plant_02", "weed_plant_02.gltf"), None, [(1.0, 1.0, 1.0), (0.3, 0.35, 1.5), (0.1, 0.1, 2.4)], False),
    "rocks_a": (os.path.join(PH, "rock_moss_set_01", "rock_moss_set_01.gltf"), None, [(0.25, 1.0, 1.0), (0.05, 1.0, 1.0)], False),
    "rocks_b": (os.path.join(PH, "rock_moss_set_02", "rock_moss_set_02.gltf"), None, [(0.25, 1.0, 1.0), (0.05, 1.0, 1.0)], False),
    # single rocks out of the two Poly Haven sets ("path#object"): placed one by one, each seated
    # on its own footprint (a whole set on one origin floats on any slope)
    **{"rock_%02d" % k: (os.path.join(PH, "rock_moss_set_01", "rock_moss_set_01.gltf") + "#rock_moss_set_01_rock%02d" % k, None,
                         [(0.3, 1.0, 1.0), (0.07, 1.0, 1.0)], False) for k in range(1, 7)},
    **{"rock_%02d" % k: (os.path.join(PH, "rock_moss_set_02", "rock_moss_set_02.gltf") + "#rock_moss_set_02_rock%02d" % k, None,
                         [(0.3, 1.0, 1.0), (0.07, 1.0, 1.0)], False) for k in range(7, 14)},
    "stump": (os.path.join(PH, "tree_stump_01", "tree_stump_01.gltf"), None, [(0.3, 1.0, 1.0), (0.06, 1.0, 1.0)], False),
    "deadwood": (os.path.join(PH, "dead_tree_trunk", "dead_tree_trunk.gltf"), None, [(0.3, 1.0, 1.0), (0.06, 1.0, 1.0)], False),
    "roots": (os.path.join(PH, "root_cluster_01", "root_cluster_01.gltf"), None, [(0.3, 1.0, 1.0), (0.06, 1.0, 1.0)], False),
    # Phase 8.1: roadside grass banks (the BlenderKit grasses of the villa beds, docs/ASSETS.md);
    # blades are geometry, decimated as a whole (not thinned as leaf cards)
    "grass_tall": (os.path.join(PH, "prepared", "grass_molinia.glb"), None, [(1.0, 0.45, 1.12), (1.0, 0.15, 1.5), (1.0, 0.05, 2.2)], False),
    "grass_clump": (os.path.join(BK, "grass_clump", "grass_clump.glb"), None, [(0.4, 1.0, 1.0), (0.12, 1.0, 1.0), (0.05, 1.0, 1.0)], False),
}


def is_leaf(mat_name):
    n = mat_name.lower()
    return any(k in n for k in ("leaf", "leaves", "fern", "frond", "needle", "nettle", "weed", "shrub")) and "bark" not in n and "trunk" not in n


def is_petiole(mat_name):
    return "petiole" in mat_name.lower()


def tris(objs):
    return sum(sum(len(p.vertices) - 2 for p in o.data.polygons) for o in objs if o.type == "MESH")


def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def import_asset(path):
    path, _, only = path.partition("#")
    if path.lower().endswith((".glb", ".gltf")):
        bpy.ops.import_scene.gltf(filepath=path)
    meshes = [o for o in bpy.context.scene.objects if o.type == "MESH"]
    if only:   # one object out of a set
        for o in meshes:
            if o.name != only:
                bpy.data.objects.remove(o, do_unlink=True)
        meshes = [o for o in bpy.context.scene.objects if o.type == "MESH"]
    # apply all transforms (parents included), then join into one object
    for o in meshes:
        mw = o.matrix_world.copy()
        o.parent = None
        o.matrix_world = mw
    for o in list(bpy.context.scene.objects):
        if o.type != "MESH":
            bpy.data.objects.remove(o, do_unlink=True)
    bpy.ops.object.select_all(action="DESELECT")
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    if len(meshes) > 1:
        bpy.ops.object.join()
    ob = bpy.context.view_layer.objects.active
    ob.name = "asset"
    return ob


def normalise(ob, height):
    me = ob.data
    zs = [v.co.z for v in me.vertices]
    z0, z1 = min(zs), max(zs)
    s = (height / (z1 - z0)) if height else 1.0
    base = [v.co for v in me.vertices if v.co.z < z0 + 0.03 * (z1 - z0)]
    cx = sum(v.x for v in base) / len(base); cy = sum(v.y for v in base) / len(base)
    for v in me.vertices:
        v.co = Vector(((v.co.x - cx) * s, (v.co.y - cy) * s, (v.co.z - z0) * s))
    me.update()
    xs = [v.co.x for v in me.vertices]; ys = [v.co.y for v in me.vertices]
    return dict(height=(z1 - z0) * s, width=max(max(xs) - min(xs), max(ys) - min(ys)), scale=s)


def shrink_images():
    """Halve oversized images; re-encode everything the engine's loader cannot read (WebP in the
    BlenderKit glTFs): PNG where there is real alpha (leaf cards), JPEG otherwise."""
    import numpy as np
    for im in list(bpy.data.images):
        if im.size[0] == 0:
            continue
        if im.size[0] > MAX_TEX or im.size[1] > MAX_TEX:
            f = MAX_TEX / max(im.size[0], im.size[1])
            im.scale(max(1, int(im.size[0] * f)), max(1, int(im.size[1] * f)))
        if im.file_format not in ("PNG", "JPEG"):
            # a fresh generated image (the exporter keeps a WebP source as WebP whatever it is told)
            px = np.empty(im.size[0] * im.size[1] * 4, np.float32)
            im.pixels.foreach_get(px)
            alpha = bool((px[3::4] < 0.98).mean() > 0.001)
            new = bpy.data.images.new(im.name + "_re", im.size[0], im.size[1], alpha=alpha)
            new.colorspace_settings.name = im.colorspace_settings.name
            new.pixels.foreach_set(px)
            new.file_format = "PNG" if alpha else "JPEG"
            new.pack()
            im.user_remap(new)


def link_alpha():
    """Some sources leave the leaf texture's alpha unconnected (opaque square cards): connect it,
    so the export carries the cut-out (alpha mode MASK/BLEND, PNG)."""
    import numpy as np
    for m in bpy.data.materials:
        if not m.node_tree:
            continue
        bsdf = next((n for n in m.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
        if not bsdf or bsdf.inputs["Alpha"].links or not bsdf.inputs["Base Color"].links:
            continue
        tex = bsdf.inputs["Base Color"].links[0].from_node
        if tex.type != "TEX_IMAGE" or not tex.image or tex.image.size[0] == 0:
            continue
        px = np.empty(tex.image.size[0] * tex.image.size[1] * 4, np.float32)
        tex.image.pixels.foreach_get(px)
        if (px[3::4] < 0.5).mean() > 0.02:
            m.node_tree.links.new(tex.outputs["Alpha"], bsdf.inputs["Alpha"])
            print("FOREST alpha linked:", m.name)


def thin_leaves(o, keep, grow, seed):
    rnd = random.Random(seed)
    bm = bmesh.new(); bm.from_mesh(o.data)
    bm.faces.ensure_lookup_table()
    seen = set(); doomed = []
    for f in bm.faces:
        if f.index in seen:
            continue
        island = []; stack = [f]; seen.add(f.index)
        while stack:
            c = stack.pop(); island.append(c)
            for e in c.edges:
                for n in e.link_faces:
                    if n.index not in seen:
                        seen.add(n.index); stack.append(n)
        if rnd.random() > keep:
            doomed.extend(island)
        elif grow != 1.0:
            verts = list({v for fc in island for v in fc.verts})
            ctr = sum((v.co for v in verts), Vector()) / len(verts)
            for v in verts:
                v.co = ctr + (v.co - ctr) * grow
    bmesh.ops.delete(bm, geom=doomed, context="FACES")
    bm.to_mesh(o.data); bm.free()


def make_lod(src, lod, wood, keep, grow):
    ob = src.copy(); ob.data = src.data.copy(); bpy.context.scene.collection.objects.link(ob)
    bpy.ops.object.select_all(action="DESELECT"); ob.select_set(True); bpy.context.view_layer.objects.active = ob
    bpy.ops.mesh.separate(type="MATERIAL")
    parts = [o for o in bpy.context.selected_objects]
    keep_parts = []
    for o in parts:
        mname = o.data.materials[o.data.polygons[0].material_index].name if o.data.polygons and o.data.materials else ""
        if lod > 0 and is_petiole(mname):
            bpy.data.objects.remove(o, do_unlink=True); continue
        if is_leaf(mname):
            if keep < 1.0 or grow != 1.0:
                thin_leaves(o, keep, grow, seed=17 + lod)
        elif wood < 1.0:
            bpy.ops.object.select_all(action="DESELECT"); o.select_set(True); bpy.context.view_layer.objects.active = o
            md = o.modifiers.new("dec", "DECIMATE"); md.ratio = wood
            bpy.ops.object.modifier_apply(modifier=md.name)
        keep_parts.append(o)
    bpy.ops.object.select_all(action="DESELECT")
    for o in keep_parts:
        o.select_set(True)
    bpy.context.view_layer.objects.active = keep_parts[0]
    if len(keep_parts) > 1:
        bpy.ops.object.join()
    return bpy.context.view_layer.objects.active


def export(ob, path):
    bpy.ops.object.select_all(action="DESELECT"); ob.select_set(True); bpy.context.view_layer.objects.active = ob
    os.makedirs(os.path.dirname(path), exist_ok=True)
    bpy.ops.export_scene.gltf(filepath=path, export_format="GLB", use_selection=True, export_yup=True, export_apply=True,
                              export_texcoords=True, export_normals=True, export_tangents=False, export_materials="EXPORT",
                              export_image_format="JPEG", export_jpeg_quality=90)   # JPEG; images with alpha are written as PNG


def unlit_materials(ob):
    """Albedo + alpha as emission (for the billboard render)."""
    for m in ob.data.materials:
        if not m or not m.node_tree:
            continue
        nt = m.node_tree
        bsdf = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
        out = next((n for n in nt.nodes if n.type == "OUTPUT_MATERIAL"), None)
        if not bsdf or not out:
            continue
        col_link = bsdf.inputs["Base Color"].links[0].from_socket if bsdf.inputs["Base Color"].links else None
        a_link = bsdf.inputs["Alpha"].links[0].from_socket if bsdf.inputs["Alpha"].links else None
        em = nt.nodes.new("ShaderNodeEmission"); tr = nt.nodes.new("ShaderNodeBsdfTransparent"); mix = nt.nodes.new("ShaderNodeMixShader")
        if col_link: nt.links.new(col_link, em.inputs["Color"])
        else: em.inputs["Color"].default_value = bsdf.inputs["Base Color"].default_value
        if a_link:
            # alpha-test like the engine (cut-off 0.5)
            gt = nt.nodes.new("ShaderNodeMath"); gt.operation = "GREATER_THAN"; gt.inputs[1].default_value = 0.5
            nt.links.new(a_link, gt.inputs[0]); nt.links.new(gt.outputs[0], mix.inputs["Fac"])
        else:
            mix.inputs["Fac"].default_value = 1.0
        nt.links.new(tr.outputs[0], mix.inputs[1]); nt.links.new(em.outputs[0], mix.inputs[2])
        nt.links.new(mix.outputs[0], out.inputs["Surface"])
        try:
            m.surface_render_method = "DITHERED"
        except Exception:
            pass


def billboard(src, info, aid, out_dir):
    """Render front + side views into one atlas and build the crossed-plane impostor."""
    sc = bpy.context.scene
    ob = src.copy(); ob.data = src.data.copy(); sc.collection.objects.link(ob)
    # private copies of the materials (the LOD exports keep the originals)
    for i, m in enumerate(ob.data.materials):
        if m:
            ob.data.materials[i] = m.copy()
    unlit_materials(ob)
    src.hide_render = True
    H, Wd = info["height"], info["width"]
    res = 512
    sc.render.engine = "BLENDER_EEVEE"
    sc.render.resolution_x = res; sc.render.resolution_y = res * 2
    sc.render.film_transparent = True
    sc.view_settings.view_transform = "Standard"
    sc.render.image_settings.file_format = "PNG"; sc.render.image_settings.color_mode = "RGBA"
    if not sc.world:
        sc.world = bpy.data.worlds.new("w")
    sc.world.use_nodes = True
    sc.world.node_tree.nodes["Background"].inputs[1].default_value = 0.0
    cam = bpy.data.objects.new("bbcam", bpy.data.cameras.new("bbcam")); sc.collection.objects.link(cam)
    cam.data.type = "ORTHO"
    span = max(H, Wd * 2.0) * 1.02
    cam.data.ortho_scale = span
    sc.camera = cam
    views = []
    for k, ang in enumerate((0.0, 90.0)):
        a = math.radians(ang)
        d = Vector((math.sin(a), -math.cos(a), 0.0))      # from the tree towards the camera
        cam.location = Vector((0, 0, span * 0.5)) + d * 200.0
        cam.rotation_euler = (math.radians(90), 0, a)
        path = os.path.join(out_dir, "_bb_view%d.png" % k)
        sc.render.filepath = path
        bpy.ops.render.render(write_still=True)
        views.append(path)
    # atlas: two views side by side (each res x 2res) -> 2res x 2res; colour dilated into the
    # transparent texels (no dark fringes once mip-mapped)
    import numpy as np
    A = np.zeros((2 * res, 2 * res, 4), np.float32)
    for k, p in enumerate(views):
        im = bpy.data.images.load(p)
        A[:, k * res:(k + 1) * res] = np.array(im.pixels[:], np.float32).reshape(2 * res, res, 4)
        bpy.data.images.remove(im)
    filled = A[..., 3] > 0.0
    rgb = A[..., :3].copy()
    for _ in range(24):
        for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            sf = np.roll(filled, (dy, dx), (0, 1)); sc_ = np.roll(rgb, (dy, dx), (0, 1))
            take = (~filled) & sf
            rgb[take] = sc_[take]; filled |= take
    A[..., :3] = rgb
    atlas = bpy.data.images.new(aid + "_billboard", res * 2, res * 2, alpha=True)
    atlas.pixels.foreach_set(A.ravel())
    atlas_path = os.path.join(out_dir, aid + "_billboard.png")
    atlas.filepath_raw = atlas_path; atlas.file_format = "PNG"; atlas.save()
    for p in views:
        os.remove(p)
    bpy.data.objects.remove(ob, do_unlink=True)
    # impostor mesh: per view a plane through the trunk axis, two single-sided quads
    half = span * 0.25          # the render is span/2 wide and span tall
    verts, faces, uvs, nrm = [], [], [], []
    for k, ang in enumerate((0.0, 90.0)):
        a = math.radians(ang)
        right = Vector((math.cos(a), math.sin(a), 0.0))
        face_n = Vector((math.sin(a), -math.cos(a), 0.0))   # towards the camera of that view
        u0 = 0.5 * k
        for side in (1.0, -1.0):
            base = len(verts)
            corners = [(-half, 0.0), (half, 0.0), (half, span), (-half, span)]
            for (rx, z) in corners:
                verts.append(right * rx + Vector((0, 0, z)))
                uvs.append((u0 + (rx + half) / (2.0 * half) * 0.5, z / span))
                n = (right * (rx / half) * 0.55 + face_n * side * 0.6 + Vector((0, 0, 0.55))).normalized()
                nrm.append(n)
            faces.append((base, base + 1, base + 2, base + 3) if side > 0 else (base + 3, base + 2, base + 1, base))
    me = bpy.data.meshes.new(aid + "_bb")
    me.from_pydata([tuple(v) for v in verts], [], faces)
    uvl = me.uv_layers.new(name="UVMap")
    for poly in me.polygons:
        for li in poly.loop_indices:
            uvl.data[li].uv = uvs[me.loops[li].vertex_index]
    me.normals_split_custom_set_from_vertices([tuple(n) for n in nrm])
    mat = bpy.data.materials.new(aid + "_billboard_leaf")
    mat.use_backface_culling = True  # the opposite view already has its own quad
    mat.use_nodes = True
    nt = mat.node_tree
    bsdf = nt.nodes["Principled BSDF"]
    tex = nt.nodes.new("ShaderNodeTexImage"); tex.image = bpy.data.images.load(atlas_path)
    nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"]); nt.links.new(tex.outputs["Alpha"], bsdf.inputs["Alpha"])
    bsdf.inputs["Roughness"].default_value = 0.8
    try:
        mat.surface_render_method = "DITHERED"
    except Exception:
        pass
    me.materials.append(mat)
    bbo = bpy.data.objects.new(aid + "_bb", me); sc.collection.objects.link(bbo)
    export(bbo, os.path.join(out_dir, aid + "_bb.glb"))
    os.remove(atlas_path)
    src.hide_render = False
    return len(faces) * 2


report = {}
rp = os.path.join(OUT, "forest_report.json")
if os.path.exists(rp):
    report = json.load(open(rp))
for aid, (src_path, height, lods, bb) in SPECIES.items():
    if ONLY and aid not in ONLY:
        continue
    if not os.path.exists(src_path.partition("#")[0]):
        print("FOREST skip %s (missing %s)" % (aid, src_path)); continue
    reset()
    ob = import_asset(src_path)
    link_alpha()
    info = normalise(ob, height)
    shrink_images()
    out_dir = os.path.join(OUT, aid)
    rec = dict(source=os.path.relpath(src_path.partition("#")[0], ROOT).replace("\\", "/") + ("#" + src_path.partition("#")[2] if "#" in src_path else ""), height=round(info["height"], 2), width=round(info["width"], 2),
               source_tris=tris([ob]), lods=[])
    for i, (wood, keep, grow) in enumerate(lods):
        lo = make_lod(ob, i, wood, keep, grow)
        rec["lods"].append(tris([lo]))
        export(lo, os.path.join(out_dir, "%s_lod%d.glb" % (aid, i)))
        bpy.data.objects.remove(lo, do_unlink=True)
    if bb:
        rec["billboard_tris"] = billboard(ob, info, aid, out_dir)
    report[aid] = rec
    print("FOREST %s h %.1f w %.1f: %d -> %s%s" % (aid, info["height"], info["width"], rec["source_tris"], rec["lods"],
                                                     " + billboard" if bb else ""))
    json.dump(report, open(rp, "w"), indent=1)
