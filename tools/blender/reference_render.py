"""Offline Cycles reference of a prepared asset, framed exactly like an engine --look shot, for
the Blender-vs-real-time comparison (Phase 4 car). Engine space (x, y up, z south) maps to
Blender space as (x, -z, y), the same conversion the glTF exporter applies.

  blender -b --factory-startup --python tools/blender/reference_render.py -- <glb> <out.png> <hdri>
      ex,ey,ez tx,ty,tz fov_deg px,py,pz yaw_deg [samples]
"""
import bpy, math, sys
from mathutils import Vector

a = sys.argv[sys.argv.index("--") + 1:]
glb, out, hdri = a[0], a[1], a[2]
eng = lambda s: (lambda v: Vector((v[0], -v[2], v[1])))([float(x) for x in s.split(",")])
eye, tgt, fov, pos, yaw = eng(a[3]), eng(a[4]), float(a[5]), eng(a[6]), float(a[7])
samples = int(a[8]) if len(a) > 8 else 128

bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
bpy.ops.import_scene.gltf(filepath=glb)
root = bpy.data.objects.new("asset", None); sc.collection.objects.link(root)
for o in list(sc.objects):
    if o is not root and o.parent is None:
        o.parent = root
root.location = pos
root.rotation_euler = (0, 0, math.radians(yaw))

# ground: neutral concrete-grey diffuse (the engine shot stands on the driveway paving)
bpy.ops.mesh.primitive_plane_add(size=200, location=(pos.x, pos.y, 0))
g = bpy.context.object; gm = bpy.data.materials.new("ground"); gm.use_nodes = True
b = gm.node_tree.nodes["Principled BSDF"]; b.inputs["Base Color"].default_value = (0.42, 0.41, 0.39, 1); b.inputs["Roughness"].default_value = 0.8
g.data.materials.append(gm)

w = bpy.data.worlds.new("w"); sc.world = w; w.use_nodes = True
env = w.node_tree.nodes.new("ShaderNodeTexEnvironment"); env.image = bpy.data.images.load(hdri)
w.node_tree.links.new(env.outputs["Color"], w.node_tree.nodes["Background"].inputs["Color"])

cam = bpy.data.objects.new("cam", bpy.data.cameras.new("cam")); sc.collection.objects.link(cam); sc.camera = cam
cam.location = eye
cam.rotation_euler = (tgt - eye).to_track_quat("-Z", "Y").to_euler()
cam.data.sensor_fit = "VERTICAL"; cam.data.angle_y = math.radians(fov)

sc.render.engine = "CYCLES"; sc.cycles.samples = samples; sc.cycles.use_denoising = True
try:
    prefs = bpy.context.preferences.addons["cycles"].preferences
    prefs.compute_device_type = "OPTIX" if any(d.type == "OPTIX" for d in prefs.get_devices_for_type("OPTIX")) else "CUDA"
    for d in prefs.devices: d.use = True
    sc.cycles.device = "GPU"
except Exception as e:
    print("GPU unavailable, CPU render:", e)
sc.view_settings.view_transform = "AgX"
sc.render.resolution_x, sc.render.resolution_y = 1920, 1080
sc.render.filepath = out
bpy.ops.render.render(write_still=True)
print("REFERENCE written", out)
