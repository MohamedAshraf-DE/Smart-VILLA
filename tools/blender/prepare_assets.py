"""Prepare downloaded third-party assets for the OpenGL engine (Blender 5.2, background).

Each recipe in assets/asset_recipes.json describes what to do with one source file
(a BlenderKit / Poly Haven GLB or .blend):

  delete       object-name substrings to remove (rig helpers, studio floors, extra props)
  keep_only    if given, keep only objects whose name contains one of these substrings
  decimate     {"min_tris": N, "ratio": r}: collapse-decimate every mesh above N triangles
  materials    [{"match": substr, base/metallic/roughness/coat/coat_roughness/
                 transmission/alpha/emission/emission_strength/rename}] applied to every
                 material whose name contains 'match' (case-insensitive)
  size         {"axis": "x"|"y"|"z"|"max", "metres": m}: uniform scale to a real dimension
  rotate_z     degrees about the vertical axis (Blender Z), applied before export
  rotate_x     degrees about X (stand up assets that were modelled lying down)
  drop_parts   {"below_z": h}: split meshes into loose parts and delete every part that
               reaches below height h (source units), e.g. the desk stand of a TV
  ground       true (default): lowest point to z = 0, centred on x/y
  lods         [[wood_ratio, leaf_keep, leaf_grow], ...] for vegetation: LOD n is written
               as <id>_lod<n>.glb. Wood (non-leaf) meshes are collapse-decimated; leaf meshes
               lose a random subset of whole leaf islands (never half a leaf) and the
               survivors grow so the canopy keeps its silhouette and coverage.
  leaf_match   material-name substrings that mark leaf meshes for "lods"
  alpha_from_luma {"match": substr, "lo": l0, "hi": l1}: blade atlases painted on black with
               no alpha channel get alpha = smoothstep(l0, l1, luminance) (cut-out)

Always applied: meshes keep only the UV layer their base-colour texture uses, moved to
TEXCOORD_0 (the engine samples UV set 0; baked BlenderKit assets map through UV set 1).

Textures: BlenderKit's converted GLBs carry WebP images (EXT_texture_webp), which the
engine's stb_image decoder cannot read, so every image is re-encoded as PNG (if it has
an alpha channel) or JPEG before export.

Output: assets/models/prepared/<id>.glb (+ a line in prepared_report.json with size and
triangle count). The source file is never modified.

  blender -b --factory-startup --python tools/blender/prepare_assets.py -- [id ...]
"""
import bpy, bmesh, json, math, os, random, sys
from mathutils import Matrix, Vector

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
RECIPES = json.load(open(os.path.join(ROOT, "assets", "asset_recipes.json"), encoding="utf-8"))
OUT = os.path.join(ROOT, "assets", "models", "prepared")
os.makedirs(OUT, exist_ok=True)
REPORT = os.path.join(OUT, "prepared_report.json")


def load(src):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    if src.lower().endswith(".blend"):
        with bpy.data.libraries.load(src, link=False) as (df, dt):
            dt.objects = df.objects
        for o in dt.objects:
            if o is not None and o.type in {"MESH", "EMPTY", "CURVE"}:
                bpy.context.scene.collection.objects.link(o)
        bpy.context.view_layer.update()
        for o in list(bpy.context.scene.objects):      # make everything real meshes
            if o.type == "CURVE":
                bpy.context.view_layer.objects.active = o
    else:
        bpy.ops.import_scene.gltf(filepath=src)


def tri_count(o):
    return sum(len(p.vertices) - 2 for p in o.data.polygons)


def apply_all(objs):
    bpy.ops.object.select_all(action="DESELECT")
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.object.convert(target="MESH")          # applies modifiers (subsurf etc.)
    bpy.ops.object.parent_clear(type="CLEAR_KEEP_TRANSFORM")
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)


def set_input(bsdf, name, value):
    i = bsdf.inputs.get(name)
    if i is None:
        return
    for l in list(i.links):
        bsdf.id_data.links.remove(l)
    i.default_value = value


def fix_material(mat, spec):
    if not mat.use_nodes:
        mat.use_nodes = True
    nt = mat.node_tree
    bsdf = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
    if bsdf is None:
        bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
        out = next(n for n in nt.nodes if n.type == "OUTPUT_MATERIAL")
        nt.links.new(bsdf.outputs[0], out.inputs[0])
    if "base" in spec:
        set_input(bsdf, "Base Color", tuple(spec["base"]) + (1.0,))
    for key, inp in (("metallic", "Metallic"), ("roughness", "Roughness"), ("coat", "Coat Weight"),
                     ("coat_roughness", "Coat Roughness"), ("transmission", "Transmission Weight"),
                     ("alpha", "Alpha"), ("emission_strength", "Emission Strength"), ("ior", "IOR")):
        if key in spec:
            set_input(bsdf, inp, spec[key])
    if "emission" in spec:
        set_input(bsdf, "Emission Color", tuple(spec["emission"]) + (1.0,))
    if "rename" in spec:
        mat.name = spec["rename"]


def drop_parts(below_z):
    for o in [o for o in bpy.context.scene.objects if o.type == "MESH"]:
        bpy.ops.object.select_all(action="DESELECT"); o.select_set(True)
        bpy.context.view_layer.objects.active = o
        bpy.ops.object.mode_set(mode="EDIT"); bpy.ops.mesh.separate(type="LOOSE")
        bpy.ops.object.mode_set(mode="OBJECT")
    for o in [o for o in bpy.context.scene.objects if o.type == "MESH"]:
        if min((o.matrix_world @ v.co).z for v in o.data.vertices) < below_z:
            bpy.data.objects.remove(o, do_unlink=True)
    # re-join the surviving parts (thousands of loose parts would become thousands of draws)
    ms = [o for o in bpy.context.scene.objects if o.type == "MESH"]
    bpy.ops.object.select_all(action="DESELECT")
    for o in ms:
        o.select_set(True)
    bpy.context.view_layer.objects.active = ms[0]
    bpy.ops.object.join()


def thin_leaves(o, keep, grow, seed):
    """Delete a random subset of whole leaf islands; enlarge the survivors about their centre."""
    rnd = random.Random(seed)
    bm = bmesh.new(); bm.from_mesh(o.data)
    bm.faces.ensure_lookup_table()
    seen, doomed = set(), []
    for f in bm.faces:
        if f.index in seen:
            continue
        island, stack = [], [f]; seen.add(f.index)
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


TMP = os.path.join(OUT, "_tmp_images")


def is_webp(img):
    if img.packed_file:
        return img.packed_file.data[8:12] == b"WEBP"
    return img.filepath.lower().endswith(".webp")


def web_safe_images():
    """Re-encode WebP images as PNG (alpha) or JPEG, so stb_image can decode them. The glTF
    exporter decides the MIME type from the packed bytes, so the image data itself is
    replaced (save a copy, load it, pack it, remap every user)."""
    os.makedirs(TMP, exist_ok=True)
    for n, img in enumerate(list(bpy.data.images)):
        if img.source != "FILE" or not is_webp(img) or img.size[0] == 0:
            continue
        alpha = img.depth in (32, 64, 128)
        path = os.path.join(TMP, "img%03d.%s" % (n, "png" if alpha else "jpg"))
        img.file_format = "PNG" if alpha else "JPEG"
        img.save(filepath=path, quality=92)
        new = bpy.data.images.load(path)
        new.colorspace_settings.name = img.colorspace_settings.name
        new.alpha_mode = img.alpha_mode
        new.pack()
        new.name = img.name + "_conv"
        img.user_remap(new)


def upstream_image(sock, depth=0):
    """First image-texture node feeding a socket (through colour adjust / mix nodes)."""
    if not sock.is_linked or depth > 6:
        return None, None
    l = sock.links[0]
    n = l.from_node
    if n.type == "TEX_IMAGE":
        return n, l.from_socket.name
    for i in n.inputs:
        if i.type in ("RGBA", "VALUE") and i.is_linked:
            r = upstream_image(i, depth + 1)
            if r[0] is not None:
                return r
    return None, None


def gltf_alpha(mat):
    """Cycles-style cut-outs (Mix Shader of Transparent BSDF and Principled, factor = leaf
    mask) are invisible to the glTF exporter. Rewrite them as a Principled BSDF whose base
    colour texture carries the mask in its alpha channel (alphaMode MASK in the engine)."""
    import numpy as np
    nt = mat.node_tree
    out = next((n for n in nt.nodes if n.type == "OUTPUT_MATERIAL" and n.is_active_output), None) \
        or next((n for n in nt.nodes if n.type == "OUTPUT_MATERIAL"), None)
    if out is None or not out.inputs["Surface"].is_linked:
        return
    mix = out.inputs["Surface"].links[0].from_node
    # walk down nested mix shaders to the one that has a Transparent BSDF input
    def find(n, d=0):
        if n.type != "MIX_SHADER" or d > 4:
            return None
        for k in (1, 2):
            if n.inputs[k].is_linked and n.inputs[k].links[0].from_node.type == "BSDF_TRANSPARENT":
                return n, k
        for k in (1, 2):
            if n.inputs[k].is_linked:
                r = find(n.inputs[k].links[0].from_node, d + 1)
                if r:
                    return r
        return None
    hit = find(mix)
    if not hit:
        return
    tmix, tslot = hit
    bsdf = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
    if bsdf is None:
        return
    mnode, msock = upstream_image(tmix.inputs[0])
    bnode, _ = upstream_image(bsdf.inputs["Base Color"])
    if mnode is None or bnode is None:
        return
    base = bnode.image
    if mnode.image == base and msock == "Alpha":
        tex = bnode
    else:
        w, h = base.size
        px = np.empty(w * h * 4, np.float32); base.pixels.foreach_get(px)
        mi = mnode.image
        if tuple(mi.size) != (w, h):
            mi.scale(w, h)
        mp = np.empty(w * h * 4, np.float32); mi.pixels.foreach_get(mp)
        a = mp[3::4] if msock == "Alpha" else mp[0::4]
        px[3::4] = a if tslot == 1 else 1.0 - a
        img = bpy.data.images.new(mat.name + "_rgba", w, h, alpha=True)
        img.pixels.foreach_set(px)
        os.makedirs(TMP, exist_ok=True)
        path = os.path.join(TMP, "%s_rgba.png" % bpy.path.clean_name(mat.name))
        img.filepath_raw = path; img.file_format = "PNG"; img.save()
        img.pack()
        tex = nt.nodes.new("ShaderNodeTexImage"); tex.image = img
        if bnode.inputs["Vector"].is_linked:
            nt.links.new(bnode.inputs["Vector"].links[0].from_socket, tex.inputs["Vector"])
    nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    nt.links.new(tex.outputs["Alpha"], bsdf.inputs["Alpha"])
    nt.links.new(bsdf.outputs[0], out.inputs["Surface"])
    print("  alpha mask baked into base colour:", mat.name)


def single_uv(meshes):
    """The engine samples TEXCOORD_0 only. Baked assets often map their textures through a
    second UV layer (glTF texCoord 1): keep just the layer the base colour texture uses."""
    for o in meshes:
        uvs = o.data.uv_layers
        if len(uvs) < 2:
            continue
        used = None
        for slot in o.material_slots:
            mat = slot.material
            if not (mat and mat.use_nodes):
                continue
            bsdf = next((n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
            tex, _ = upstream_image(bsdf.inputs["Base Color"]) if bsdf else (None, None)
            if tex and tex.inputs["Vector"].is_linked:
                src = tex.inputs["Vector"].links[0].from_node
                if src.type == "UVMAP" and src.uv_map:
                    used = src.uv_map
        if used is None or used not in uvs or uvs[0].name == used:
            for l in list(uvs)[1:]:
                uvs.remove(l)
            continue
        for l in [l for l in uvs if l.name != used]:
            uvs.remove(l)
        print("  %s: kept UV layer '%s' (used by the textures)" % (o.name, used))
    for mat in bpy.data.materials:
        if mat.use_nodes:
            for n in mat.node_tree.nodes:
                if n.type == "UVMAP":
                    n.uv_map = ""


def alpha_from_luma(mat, lo, hi):
    """Blade atlases painted on black without an alpha channel: alpha = smoothstep(lo, hi,
    luminance) of the base colour texture, exported as a cut-out (alphaMode MASK)."""
    import numpy as np
    nt = mat.node_tree
    bsdf = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
    tex, _ = upstream_image(bsdf.inputs["Base Color"]) if bsdf else (None, None)
    if tex is None:
        return
    base = tex.image; w, h = base.size
    px = np.empty(w * h * 4, np.float32); base.pixels.foreach_get(px)
    rgb = px.reshape(-1, 4)[:, :3]
    l = rgb @ np.array([0.2126, 0.7152, 0.0722], np.float32)
    t = np.clip((l - lo) / (hi - lo), 0.0, 1.0)
    px[3::4] = t * t * (3.0 - 2.0 * t)
    img = bpy.data.images.new(mat.name + "_rgba", w, h, alpha=True)
    img.pixels.foreach_set(px)
    os.makedirs(TMP, exist_ok=True)
    path = os.path.join(TMP, "%s_luma_rgba.png" % bpy.path.clean_name(mat.name))
    img.filepath_raw = path; img.file_format = "PNG"; img.save(); img.pack()
    tex.image = img
    nt.links.new(tex.outputs["Alpha"], bsdf.inputs["Alpha"])
    print("  alpha from luminance:", mat.name)


def decimate(o, ratio):
    m = o.modifiers.new("dec", "DECIMATE")
    m.ratio = ratio
    m.use_collapse_triangulate = True
    bpy.context.view_layer.objects.active = o
    bpy.ops.object.select_all(action="DESELECT"); o.select_set(True)
    bpy.ops.object.modifier_apply(modifier="dec")


def export(path):
    web_safe_images()
    bpy.ops.export_scene.gltf(filepath=path, export_format="GLB", export_apply=True, export_yup=True,
                              export_image_format="AUTO", export_materials="EXPORT")


def prepare(rid, r):
    src = os.path.join(ROOT, r["source"])
    load(src)
    # bake every mesh to world space first (bone-parented wheels, armature modifiers,
    # parent chains), THEN drop rigs, empties and unwanted objects
    apply_all([o for o in bpy.context.scene.objects if o.type == "MESH"])
    if r.get("rotate_x"):
        ms = [o for o in bpy.context.scene.objects if o.type == "MESH"]
        for o in ms:     # matrix, not rotation_euler: glTF imports use quaternion rotation mode
            o.matrix_world = Matrix.Rotation(math.radians(r["rotate_x"]), 4, "X") @ o.matrix_world
        apply_all(ms)
    if "drop_parts" in r:
        drop_parts(r["drop_parts"]["below_z"])
    for o in list(bpy.context.scene.objects):
        name = o.name.lower()
        drop = any(s.lower() in name for s in r.get("delete", []))
        if r.get("keep_only") and o.type == "MESH":
            drop = drop or not any(s.lower() in name for s in r["keep_only"])
        if drop or o.type != "MESH":
            bpy.data.objects.remove(o, do_unlink=True)
    meshes = [o for o in bpy.context.scene.objects if o.type == "MESH"]

    before = sum(tri_count(o) for o in meshes)
    d = r.get("decimate")
    if d:
        for o in meshes:
            if tri_count(o) > d["min_tris"]:
                decimate(o, d["ratio"])

    single_uv(meshes)
    for mat in bpy.data.materials:
        if mat.use_nodes:
            gltf_alpha(mat)
    al = r.get("alpha_from_luma")
    if al:
        for mat in bpy.data.materials:
            if mat.use_nodes and al["match"].lower() in mat.name.lower():
                alpha_from_luma(mat, al["lo"], al["hi"])
    for spec in r.get("materials", []):
        for mat in bpy.data.materials:
            if spec["match"].lower() in mat.name.lower():
                fix_material(mat, spec)

    # real-world size, orientation, grounding
    def bounds():
        lo, hi = Vector((1e9,) * 3), Vector((-1e9,) * 3)
        for o in meshes:
            for v in o.data.vertices:
                w = o.matrix_world @ v.co
                lo, hi = Vector(map(min, lo, w)), Vector(map(max, hi, w))
        return lo, hi
    if r.get("rotate_z"):
        for o in meshes:
            o.matrix_world = Matrix.Rotation(math.radians(r["rotate_z"]), 4, "Z") @ o.matrix_world
        apply_all(meshes)
    lo, hi = bounds()
    if "size" in r:
        dims = hi - lo
        ax = r["size"]["axis"]
        cur = max(dims) if ax == "max" else dims["xyz".index(ax)]
        s = r["size"]["metres"] / cur
        for o in meshes:
            o.scale = (s, s, s)
            o.location = o.location * s
        apply_all(meshes)
        lo, hi = bounds()
    if r.get("ground", True):
        off = Vector(((lo.x + hi.x) / 2, (lo.y + hi.y) / 2, lo.z))
        for o in meshes:
            o.location -= off
        apply_all(meshes)
        lo, hi = bounds()
    dims = hi - lo
    if r.get("lods"):
        return prepare_lods(rid, r, before, dims)
    after = sum(tri_count(o) for o in meshes)
    out = os.path.join(OUT, rid + ".glb")
    export(out)
    print("PREPARED %s: %d -> %d triangles, %.2f x %.2f x %.2f m (w x d x h), %s" %
          (rid, before, after, dims.x, dims.y, dims.z, os.path.relpath(out, ROOT)))
    return {"triangles_source": before, "triangles": after, "size_m": [round(dims.x, 3), round(dims.y, 3), round(dims.z, 3)],
            "file": os.path.relpath(out, ROOT).replace("\\", "/"), "source": r["source"]}


def prepare_lods(rid, r, before, dims):
    """Save the normalised scene once, then derive each LOD from that copy."""
    base = os.path.join(OUT, "_%s_base.blend" % rid)
    bpy.ops.wm.save_as_mainfile(filepath=base)
    leaf = [m.lower() for m in r.get("leaf_match", ["leaf", "leaves"])]
    files, tris = [], []
    for n, (wood, keep, grow) in enumerate(r["lods"]):
        bpy.ops.wm.open_mainfile(filepath=base)
        ms = [o for o in bpy.context.scene.objects if o.type == "MESH"]
        for o in ms:                                   # one material per object
            if len(o.material_slots) > 1:
                bpy.ops.object.select_all(action="DESELECT"); o.select_set(True)
                bpy.context.view_layer.objects.active = o
                bpy.ops.object.mode_set(mode="EDIT"); bpy.ops.mesh.separate(type="MATERIAL")
                bpy.ops.object.mode_set(mode="OBJECT")
        for o in [o for o in bpy.context.scene.objects if o.type == "MESH"]:
            mat = o.active_material.name.lower() if o.active_material else ""
            if any(k in mat for k in leaf):
                if keep < 0.999 or grow != 1.0:
                    thin_leaves(o, keep, grow, seed=17 + n)
            elif wood < 0.999 and tri_count(o) > 200:
                decimate(o, wood)
        t = sum(tri_count(o) for o in bpy.context.scene.objects if o.type == "MESH")
        out = os.path.join(OUT, "%s_lod%d.glb" % (rid, n))
        export(out)
        files.append(os.path.relpath(out, ROOT).replace("\\", "/")); tris.append(t)
        print("PREPARED %s lod%d: %d -> %d triangles" % (rid, n, before, t))
    os.remove(base)
    return {"triangles_source": before, "lod_triangles": tris, "size_m": [round(dims.x, 3), round(dims.y, 3), round(dims.z, 3)],
            "files": files, "source": r["source"]}


import atexit, shutil
atexit.register(lambda: shutil.rmtree(TMP, ignore_errors=True))
args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
report = json.load(open(REPORT, encoding="utf-8")) if os.path.exists(REPORT) else {}
for rid, r in RECIPES.items():
    if rid.startswith("_") or (args and rid not in args):
        continue
    report[rid] = prepare(rid, r)
    json.dump(report, open(REPORT, "w", encoding="utf-8"), indent=1)
