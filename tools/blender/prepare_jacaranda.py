"""
prepare_jacaranda.py - Blender background script that turns Poly Haven's
jacaranda_tree (3.86 M triangles, leaf alpha missing from the JPEG glTF) into a
real-time friendly asset for the OpenGL renderer and for the later Unity port.

Steps
  1. import the original glTF (real-world scale, ~19 m tall)
  2. split the single mesh by material (trunk / branches / leaves)
  3. trunk + branches: Decimate (collapse) -> ~12 % of the triangles; bark is only
     seen from >10 m so the silhouette loss is not visible
  4. leaves: delete a random subset of whole leaf islands (never cut a leaf in half),
     keeping KEEP_LEAVES of them; enlarge the survivors slightly to keep canopy density
  5. merge leaves_diff (RGB) + leaves_alpha (grey) into one RGBA PNG so the alpha
     test in the shader has data
  6. export GLB (Y-up, textures embedded) -> assets/models/jacaranda_tree_opt/

Run:
  blender -b --factory-startup --python tools/blender/prepare_jacaranda.py -- <project_root>
"""
import bpy, bmesh, sys, os, random
import numpy as np

root = sys.argv[sys.argv.index('--') + 1]
src_dir = os.path.join(root, 'assets', 'models', 'jacaranda_tree')
out_dir = os.path.join(root, 'assets', 'models', 'jacaranda_tree_opt')
os.makedirs(out_dir, exist_ok=True)

TRUNK_RATIO = 0.12
KEEP_LEAVES = 0.30
LEAF_GROW = 1.25
random.seed(7)

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=os.path.join(src_dir, 'jacaranda_tree.gltf'))
obj = [o for o in bpy.context.scene.objects if o.type == 'MESH'][0]
bpy.context.view_layer.objects.active = obj
obj.select_set(True)
bpy.ops.object.mode_set(mode='EDIT')
bpy.ops.mesh.separate(type='MATERIAL')
bpy.ops.object.mode_set(mode='OBJECT')


def tri_count(o):
    return sum(len(p.vertices) - 2 for p in o.data.polygons)


before = sum(tri_count(o) for o in bpy.context.scene.objects if o.type == 'MESH')
for o in [o for o in bpy.context.scene.objects if o.type == 'MESH']:
    mat = o.active_material.name if o.active_material else ''
    bpy.context.view_layer.objects.active = o
    if 'leaves' in mat:
        bm = bmesh.new(); bm.from_mesh(o.data)
        bm.faces.ensure_lookup_table()
        seen = set(); doomed = []
        for f in bm.faces:                                   # flood-fill leaf islands
            if f.index in seen: continue
            island = []; stack = [f]; seen.add(f.index)
            while stack:
                c = stack.pop(); island.append(c)
                for e in c.edges:
                    for n in e.link_faces:
                        if n.index not in seen:
                            seen.add(n.index); stack.append(n)
            if random.random() > KEEP_LEAVES:
                doomed.extend(island)
            else:                                            # grow survivor around its centre
                verts = list({v for fc in island for v in fc.verts})
                ctr = verts[0].co.copy()
                for v in verts[1:]:
                    ctr += v.co
                ctr /= len(verts)
                for v in verts:
                    v.co = ctr + (v.co - ctr) * LEAF_GROW
        bmesh.ops.delete(bm, geom=doomed, context='FACES')
        bm.to_mesh(o.data); bm.free()

        # RGBA leaf texture: colour from diff, alpha from the separate alpha map
        tex = os.path.join(src_dir, 'textures')
        diff = bpy.data.images.load(os.path.join(tex, 'jacaranda_tree_leaves_diff_2k.jpg'))
        alpha = bpy.data.images.load(os.path.join(tex, 'jacaranda_tree_leaves_alpha_2k.jpg'))
        w, h = diff.size
        if tuple(alpha.size) != (w, h): alpha.scale(w, h)
        px = np.array(diff.pixels[:], dtype=np.float32).reshape(-1, 4)
        px[:, 3] = np.array(alpha.pixels[:], dtype=np.float32).reshape(-1, 4)[:, 0]
        rgba = bpy.data.images.new('jacaranda_tree_leaves_rgba', w, h, alpha=True)
        rgba.pixels[:] = px.ravel()
        rgba.filepath_raw = os.path.join(out_dir, 'jacaranda_tree_leaves_rgba.png')
        rgba.file_format = 'PNG'; rgba.save()
        m = o.active_material
        nt = m.node_tree
        bsdf = next(n for n in nt.nodes if n.type == 'BSDF_PRINCIPLED')
        for l in list(bsdf.inputs['Base Color'].links) + list(bsdf.inputs['Alpha'].links):
            nt.links.remove(l)
        tn = nt.nodes.new('ShaderNodeTexImage'); tn.image = rgba
        nt.links.new(tn.outputs['Color'], bsdf.inputs['Base Color'])
        nt.links.new(tn.outputs['Alpha'], bsdf.inputs['Alpha'])
    else:
        mod = o.modifiers.new('decimate', 'DECIMATE')
        mod.ratio = TRUNK_RATIO
        bpy.ops.object.modifier_apply(modifier=mod.name)

after = sum(tri_count(o) for o in bpy.context.scene.objects if o.type == 'MESH')
print('JACARANDA triangles before %d after %d' % (before, after))

bpy.ops.export_scene.gltf(filepath=os.path.join(out_dir, 'jacaranda_tree_opt.glb'),
                          export_format='GLB', export_yup=True, export_apply=True,
                          export_image_format='AUTO')
print('JACARANDA exported', os.path.join(out_dir, 'jacaranda_tree_opt.glb'))
