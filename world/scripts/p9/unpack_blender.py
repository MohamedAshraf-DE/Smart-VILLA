"""Unpacks a compressed GLB (Draco, WebP) into plain glTF + PNG for the numpy tools:
  blender -b --factory-startup --python unpack_blender.py -- in.glb out_dir name max_texture"""
import bpy, sys, os
src, out, name, size = sys.argv[sys.argv.index("--") + 1:]; os.makedirs(out, exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True); bpy.ops.import_scene.gltf(filepath=src)
for o in list(bpy.data.objects):
    if o.type != "MESH": continue
    bpy.context.view_layer.objects.active = o; [x.select_set(False) for x in bpy.context.selected_objects]; o.select_set(True)
for o in bpy.context.scene.objects: o.select_set(True)
bpy.ops.object.parent_clear(type="CLEAR_KEEP_TRANSFORM"); bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
for i in bpy.data.images:
    if max(i.size) > int(size): f = int(size) / max(i.size); i.scale(max(1, int(i.size[0] * f)), max(1, int(i.size[1] * f)))
bpy.ops.export_scene.gltf(filepath=os.path.join(out, name + ".gltf"), export_format="GLTF_SEPARATE", export_texture_dir="textures", export_image_format="AUTO", export_apply=True, export_tangents=False)
for o in bpy.context.scene.objects:
    if o.type == "MESH": print("UNPACK", name, o.name[:30], len(o.data.polygons), [round(x, 2) for x in o.dimensions], [m.name for m in o.data.materials])
