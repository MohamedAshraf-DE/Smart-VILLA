"""Blender (background) inspection of every model under assets/models.
Prints real-world dimensions (m), triangle counts, materials and alpha settings.
Run: blender -b --factory-startup --python tools/blender/inspect_models.py -- <assets/models>"""
import bpy, sys, os, json
from mathutils import Vector
root = sys.argv[sys.argv.index('--') + 1]
report = {}
for d in sorted(os.listdir(root)):
    folder = os.path.join(root, d)
    files = [f for f in os.listdir(folder) if f.endswith(('.gltf', '.glb'))]
    if not files: continue
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=os.path.join(folder, files[0]))
    mn = Vector((1e9,) * 3); mx = -mn; tris = 0; mats = {}
    deps = bpy.context.evaluated_depsgraph_get()
    for o in bpy.context.scene.objects:
        if o.type != 'MESH': continue
        for c in o.bound_box:
            w = o.matrix_world @ Vector(c)
            mn = Vector(map(min, mn, w)); mx = Vector(map(max, mx, w))
        m = o.evaluated_get(deps).to_mesh(); m.calc_loop_triangles(); tris += len(m.loop_triangles)
        for s in o.material_slots:
            if s.material:
                mt = s.material
                mats[mt.name] = dict(blend=getattr(mt, 'surface_render_method', '?'),
                                     alpha_tex=any(l.to_socket.name == 'Alpha' for l in mt.node_tree.links) if mt.use_nodes else False)
    report[d] = dict(file=files[0], size_m=[round(v, 3) for v in (mx - mn)], min=[round(v, 3) for v in mn],
                     tris=tris, materials=mats)
print("REPORT_JSON " + json.dumps(report))
