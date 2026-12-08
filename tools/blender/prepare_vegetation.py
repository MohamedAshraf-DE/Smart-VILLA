"""
prepare_vegetation.py - Blender background script: real-time LODs for the Poly Haven
trees and rocks used in the villa garden (originals stay untouched as the source).

For each asset and each LOD level:
  * split the mesh by material (trunk / branches / leaves)
  * wood: Decimate (collapse) to a ratio per LOD
  * leaves (modelled geometry): delete a random subset of whole leaf islands (a leaf
    is never cut in half) and enlarge the survivors so the canopy keeps its density
  * export GLB (Y-up, textures embedded)  ->  assets/models/<id>_lod/<id>_lod<N>.glb
The renderer switches LODs by camera distance (SceneNode::lodMin / lodMax).

Run:
  blender -b --factory-startup --python tools/blender/prepare_vegetation.py -- <project_root>
"""
import bpy, bmesh, sys, os, random, json

root = sys.argv[sys.argv.index('--') + 1]
models = os.path.join(root, 'assets', 'models')

# id: list of (wood decimate ratio, leaf keep fraction, leaf grow) per LOD
ASSETS = {
    'island_tree_01': [(0.20, 0.30, 1.20), (0.05, 0.08, 1.70), (0.015, 0.02, 2.6)],
    'island_tree_02': [(0.20, 0.30, 1.20), (0.05, 0.08, 1.70), (0.015, 0.02, 2.6)],
    'tree_small_02':  [(0.20, 0.22, 1.25), (0.05, 0.06, 1.80), (0.015, 0.015, 2.8)],
    'boulder_01':     [(0.12, 1.0, 1.0), (0.03, 1.0, 1.0)],
}


def tri_count(o):
    return sum(len(p.vertices) - 2 for p in o.data.polygons)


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
            ctr = verts[0].co.copy()
            for v in verts[1:]:
                ctr += v.co
            ctr /= len(verts)
            for v in verts:
                v.co = ctr + (v.co - ctr) * grow
    bmesh.ops.delete(bm, geom=doomed, context='FACES')
    bm.to_mesh(o.data); bm.free()


report = {}
only = sys.argv[sys.argv.index('--') + 2:] if len(sys.argv) > sys.argv.index('--') + 2 else None
for aid, lods in ASSETS.items():
    if only and aid not in only:
        continue
    src = os.path.join(models, aid, aid + '.gltf')
    out_dir = os.path.join(models, aid + '_lod')
    os.makedirs(out_dir, exist_ok=True)
    report[aid] = []
    for lod, (wood, keep, grow) in enumerate(lods):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.gltf(filepath=src)
        meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH']
        before = sum(tri_count(o) for o in meshes)
        for o in meshes:
            bpy.ops.object.select_all(action='DESELECT')
            bpy.context.view_layer.objects.active = o
            o.select_set(True)
            if len(o.material_slots) > 1:
                bpy.ops.object.mode_set(mode='EDIT')
                bpy.ops.mesh.separate(type='MATERIAL')
                bpy.ops.object.mode_set(mode='OBJECT')
        for o in [o for o in bpy.context.scene.objects if o.type == 'MESH']:
            mat = o.active_material.name.lower() if o.active_material else ''
            bpy.context.view_layer.objects.active = o
            if 'leaves' in mat or 'leaf' in mat:
                thin_leaves(o, keep, grow, seed=11 + lod)
            elif wood < 0.999:
                mod = o.modifiers.new('decimate', 'DECIMATE')
                mod.ratio = wood
                bpy.ops.object.modifier_apply(modifier=mod.name)
        after = sum(tri_count(o) for o in bpy.context.scene.objects if o.type == 'MESH')
        path = os.path.join(out_dir, '%s_lod%d.glb' % (aid, lod))
        bpy.ops.export_scene.gltf(filepath=path, export_format='GLB', export_yup=True, export_apply=True,
                                  export_image_format='AUTO')
        report[aid].append(dict(lod=lod, before=before, after=after, file=os.path.relpath(path, root).replace('\\', '/')))
        print('VEG %s lod%d: %d -> %d triangles' % (aid, lod, before, after))

print('VEG_REPORT ' + json.dumps(report))
