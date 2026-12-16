"""Look at finished levels side by side: blender -b --factory-startup --python preview.py -- out.png width_m file.glb ..."""
import bpy, sys, math
a = sys.argv[sys.argv.index("--") + 1:]; bpy.ops.wm.read_factory_settings(use_empty=True); sc = bpy.context.scene; x = 0.0; step = float(a[1]); top = 0.0
for f in a[2:]:
    bpy.ops.import_scene.gltf(filepath=f)
    for o in bpy.context.selected_objects:
        if o.parent is None: o.location.x += x
        if o.type == "MESH": top = max(top, max((o.matrix_world @ v.co).z for v in o.data.vertices))
    x += step
w = bpy.data.worlds.new("w"); sc.world = w; w.use_nodes = True; w.node_tree.nodes["Background"].inputs[0].default_value = (.55, .65, .8, 1); w.node_tree.nodes["Background"].inputs[1].default_value = 0.9
s = bpy.data.objects.new("s", bpy.data.lights.new("s", "SUN")); s.data.energy = 3.5; s.rotation_euler = (math.radians(50), 0, math.radians(35)); sc.collection.objects.link(s)
c = bpy.data.objects.new("c", bpy.data.cameras.new("c")); sc.collection.objects.link(c); sc.camera = c; n = len(a) - 2; W = n * step
c.data.type = "ORTHO"; c.data.ortho_scale = max(W, (top + 1) * 16 / 9 if n > 1 else top + 1); c.location = ((n - 1) * step / 2, -60, top / 2); c.rotation_euler = (math.radians(90), 0, 0)
sc.render.engine = "BLENDER_EEVEE"; sc.render.resolution_x = 1920; sc.render.resolution_y = int(1920 * min(1.2, (top + 1) / c.data.ortho_scale)); sc.render.filepath = a[0]; sc.render.image_settings.file_format = "JPEG"; bpy.ops.render.render(write_still=True)
