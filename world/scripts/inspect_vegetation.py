"""Inspect downloaded vegetation GLBs: per material triangles, textures, size; render a lineup.

  blender -b --factory-startup --python world/scripts/inspect_vegetation.py -- <out.png> <glb> [<glb> ...]
"""
import bpy, os, sys, math
from mathutils import Vector

args = sys.argv[sys.argv.index("--") + 1:]
out, files = args[0], args[1:]
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
x = 0.0
for f in files:
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=f)
    objs = [o for o in bpy.data.objects if o not in before and o.type == "MESH"]
    mn = Vector((1e9, 1e9, 1e9)); mx = -mn
    per = {}
    for o in objs:
        for v in o.bound_box:
            w = o.matrix_world @ Vector(v)
            mn = Vector(map(min, mn, w)); mx = Vector(map(max, mx, w))
        for p in o.data.polygons:
            m = o.data.materials[p.material_index].name if o.data.materials else "-"
            per[m] = per.get(m, 0) + len(p.vertices) - 2
    texs = {}
    for o in objs:
        for m in o.data.materials:
            if m and m.node_tree:
                for n in m.node_tree.nodes:
                    if n.type == "TEX_IMAGE" and n.image:
                        texs[n.image.name] = tuple(n.image.size)
    size = mx - mn
    print("ASSET %s size %.1f x %.1f x %.1f m tris %d" % (os.path.basename(f), size.x, size.y, size.z, sum(per.values())))
    for k, v in per.items():
        print("   mat %-40s %8d" % (k, v))
    for k, v in texs.items():
        print("   tex %-40s %s" % (k, v))
    # line them up, normalised to 12 m tall for the lineup
    s = 12.0 / max(size.z, 1e-3)
    roots = [o for o in bpy.data.objects if o not in before and o.parent is None]
    for r in roots:
        r.scale = (r.scale[0] * s, r.scale[1] * s, r.scale[2] * s)
        r.location = (r.location[0] * s + x - (mn.x + mx.x) * 0.5 * s, r.location[1] * s - (mn.y + mx.y) * 0.5 * s, r.location[2] * s - mn.z * s)
    x += 10.0
cam = bpy.data.objects.new("cam", bpy.data.cameras.new("cam"))
sc.collection.objects.link(cam)
cam.data.type = "ORTHO"; cam.data.ortho_scale = max(14.0, x + 2)
cam.location = ((x - 10.0) * 0.5, -60, 6.5); cam.rotation_euler = (math.radians(90), 0, 0)
sc.camera = cam
sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", "SUN")); sun.data.energy = 3.5
sun.rotation_euler = (math.radians(50), 0, math.radians(30)); sc.collection.objects.link(sun)
sc.world = bpy.data.worlds.new("w"); sc.world.use_nodes = True
sc.world.node_tree.nodes["Background"].inputs[0].default_value = (0.5, 0.55, 0.6, 1); sc.world.node_tree.nodes["Background"].inputs[1].default_value = 0.8
sc.render.engine = "BLENDER_EEVEE"
sc.render.resolution_x = int(160 * max(1, len(files))); sc.render.resolution_y = 260
sc.render.film_transparent = False
sc.render.filepath = out
bpy.ops.render.render(write_still=True)
