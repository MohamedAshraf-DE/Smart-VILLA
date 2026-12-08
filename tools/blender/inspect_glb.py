"""Inspect a downloaded GLB/.blend asset: size, triangles, objects and a material summary
(base colour, metallic, roughness, transmission, textures), plus an Eevee preview render
lit by one of the project's HDRIs. Used to judge an asset BEFORE it goes into the engine,
so a poor look can be traced to the source model rather than to our renderer.

  blender -b --factory-startup --python tools/blender/inspect_glb.py -- <file> <preview.png> [hdri]
"""
import bpy, bmesh, math, os, sys
from mathutils import Vector

a = sys.argv[sys.argv.index("--") + 1:]
src, out = a[0], a[1]
hdri = a[2] if len(a) > 2 else None
bpy.ops.wm.read_factory_settings(use_empty=True)
if src.lower().endswith(".blend"):
    with bpy.data.libraries.load(src, link=False) as (df, dt):
        dt.objects = df.objects
    for o in dt.objects:
        if o is not None:
            bpy.context.scene.collection.objects.link(o)
else:
    bpy.ops.import_scene.gltf(filepath=src)

meshes = [o for o in bpy.context.scene.objects if o.type == "MESH"]
dg = bpy.context.evaluated_depsgraph_get()
tris, lo, hi = 0, Vector((1e9,) * 3), Vector((-1e9,) * 3)
for o in meshes:
    e = o.evaluated_get(dg)
    m = e.to_mesh()
    tris += sum(len(p.vertices) - 2 for p in m.polygons)
    for v in m.vertices:
        w = o.matrix_world @ v.co
        lo, hi = Vector(map(min, lo, w)), Vector(map(max, hi, w))
    e.to_mesh_clear()
size = hi - lo
print("ASSET %s: %d mesh objects, %d triangles, size %.2f x %.2f x %.2f m (x y z)" %
      (os.path.basename(src), len(meshes), tris, size.x, size.y, size.z))

for mat in bpy.data.materials:
    if not mat.use_nodes:
        continue
    bsdf = next((n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
    tex = [n.image.name for n in mat.node_tree.nodes if n.type == "TEX_IMAGE" and n.image]
    if bsdf:
        def val(name):
            i = bsdf.inputs.get(name)
            if i is None:
                return "-"
            if i.is_linked:
                return "tex"
            v = i.default_value
            return "(%.2f %.2f %.2f)" % tuple(v[:3]) if hasattr(v, "__len__") else "%.2f" % v
        print("  MAT %-28s base %-20s metal %-5s rough %-5s transm %-5s coat %-5s tex %d %s" %
              (mat.name[:28], val("Base Color"), val("Metallic"), val("Roughness"), val("Transmission Weight"),
               val("Coat Weight"), len(tex), ",".join(t[:18] for t in tex[:3])))
    else:
        print("  MAT %-28s (no principled BSDF)" % mat.name[:28])

# preview: 3/4 view, HDRI world, Eevee
sc = bpy.context.scene
sc.render.engine = "BLENDER_EEVEE" if "BLENDER_EEVEE" in [e.identifier for e in bpy.types.RenderSettings.bl_rna.properties["engine"].enum_items] else "BLENDER_EEVEE_NEXT"
sc.render.resolution_x, sc.render.resolution_y = 960, 600
sc.view_settings.view_transform = "AgX"
world = bpy.data.worlds.new("w"); sc.world = world; world.use_nodes = True
nt = world.node_tree
if hdri and os.path.exists(hdri):
    env = nt.nodes.new("ShaderNodeTexEnvironment"); env.image = bpy.data.images.load(hdri)
    nt.links.new(env.outputs[0], nt.nodes["Background"].inputs[0])
else:
    nt.nodes["Background"].inputs[0].default_value = (0.6, 0.65, 0.75, 1)
ground = bpy.data.meshes.new("g"); bm = bmesh.new(); bmesh.ops.create_grid(bm, x_segments=1, y_segments=1, size=40); bm.to_mesh(ground)
g = bpy.data.objects.new("ground", ground); sc.collection.objects.link(g); g.location.z = lo.z
gm = bpy.data.materials.new("gm"); gm.use_nodes = True
gm.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.35, 0.34, 0.32, 1)
gm.node_tree.nodes["Principled BSDF"].inputs["Roughness"].default_value = 0.6
g.data.materials.append(gm)
c = (lo + hi) / 2
r = max(size.x, size.y, size.z) * 1.35
cam = bpy.data.objects.new("cam", bpy.data.cameras.new("cam")); sc.collection.objects.link(cam); sc.camera = cam
cam.data.lens = 45
cam.location = c + Vector((r * 0.95, -r * 1.0, r * 0.45))
d = c - cam.location
cam.rotation_euler = d.to_track_quat("-Z", "Y").to_euler()
sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", "SUN")); sc.collection.objects.link(sun)
sun.data.energy = 3.0; sun.rotation_euler = (math.radians(50), 0, math.radians(30))
sc.render.filepath = out
bpy.ops.render.render(write_still=True)
print("PREVIEW", out)
