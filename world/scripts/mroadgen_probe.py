"""Probe how MRoadGen consumes its input: report the generator mesh, then feed it a test
centreline over a sloped, banked test terrain and report the evaluated output per material.

  blender -b world/blender/MRoadGen_SmartVilla_work.blend --factory-startup --python world/scripts/mroadgen_probe.py -- [out.png]
"""
import bpy, bmesh, math, sys
from mathutils import Vector

args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
gen = bpy.data.objects["MRoadGenerator"]
me = gen.data
print("GEN mesh: verts %d edges %d faces %d attrs %s" % (len(me.vertices), len(me.edges), len(me.polygons),
      [(a.name, a.domain, a.data_type) for a in me.attributes]))
print("GEN vgroups", [g.name for g in gen.vertex_groups])
print("first verts", [tuple(round(c, 2) for c in v.co) for v in me.vertices[:6]])
mod = gen.modifiers["MRoadGenerator"]
ids = {it.name: it.identifier for it in mod.node_group.interface.items_tree if getattr(it, "in_out", "") == "INPUT" and it.item_type == "SOCKET"}
for k in ("Viewport", "Render", "Type", "Terrain Object", "Raycast", "Road Width", "GuardRails Assign", "Embankment", "Markings Disable", "Outlines Disable", "Sidewalk Assign"):
    print("  input", k, getattr(mod.properties.inputs, ids[k]).value)

# --- test terrain: 120 x 80 m, sloping 8 % along +y, cross-fall 4 % along x
bm = bmesh.new()
N, S = 120, 1.0
verts = {}
for j in range(81):
    for i in range(N + 1):
        x, y = -60 + i * S, -10 + j * S
        verts[i, j] = bm.verts.new((x, y, 0.08 * y + 0.04 * x))
for j in range(80):
    for i in range(N):
        bm.faces.new((verts[i, j], verts[i + 1, j], verts[i + 1, j + 1], verts[i, j + 1]))
tm = bpy.data.meshes.new("ProbeTerrain")
bm.to_mesh(tm)
terrain = bpy.data.objects.new("ProbeTerrain", tm)
bpy.context.scene.collection.objects.link(terrain)

# --- test centreline: an S-curve as a polyline of edges
pts = []
for k in range(121):
    t = k / 120.0
    pts.append((25 * math.sin(t * 2 * math.pi) * (1 - t), -5 + 70 * t, 20.0))
bm = bmesh.new()
vs = [bm.verts.new(p) for p in pts]
for a, b in zip(vs, vs[1:]):
    bm.edges.new((a, b))
cm = bpy.data.meshes.new("ProbeCenterline")
bm.to_mesh(cm)
gen.data = cm
def setin(k, v):
    getattr(mod.properties.inputs, ids[k]).value = v
setin("Terrain Object", terrain)
setin("GuardRails Assign", True)
setin("Road Width", 7.0)
gen.data.update()
dg = bpy.context.evaluated_depsgraph_get()
ev = gen.evaluated_get(dg)
em = ev.to_mesh()
print("EVAL verts %d faces %d" % (len(em.vertices), len(em.polygons)))
print("EVAL attrs", [(a.name, a.domain, a.data_type) for a in em.attributes])
print("EVAL uv", [u.name for u in em.uv_layers])
mats = [m.name if m else None for m in ev.material_slots and [s.material for s in ev.material_slots] or []]
print("EVAL materials", mats)
from collections import Counter
cnt = Counter(p.material_index for p in em.polygons)
for mi, n in sorted(cnt.items()):
    zs = [em.vertices[v].co.z for p in em.polygons if p.material_index == mi for v in p.vertices]
    print("  mat %d %-28s faces %6d z %.2f..%.2f" % (mi, mats[mi] if mi < len(mats) else "?", n, min(zs), max(zs)))
# sample the road surface across the centre at y=30: does it follow the cross-fall?
import bpy_extras
mid = [v.co for v in em.vertices if abs(v.co.y - 30) < 0.4]
mid.sort(key=lambda c: c.x)
print("cross-section near y=30:", [(round(c.x, 2), round(c.z, 3)) for c in mid[:: max(1, len(mid) // 12)]])
# instances (guardrail posts etc.)
inst = [i for i in dg.object_instances if i.is_instance and i.parent and i.parent.original == gen]
print("instances", len(inst), Counter(i.object.original.name for i in inst).most_common(8))
if args:
    sc = bpy.context.scene
    cam = bpy.data.objects.new("cam", bpy.data.cameras.new("cam"))
    sc.collection.objects.link(cam)
    cam.location = (40, -30, 60)
    cam.rotation_euler = (math.radians(50), 0, math.radians(40))
    sc.camera = cam
    sc.render.engine = "BLENDER_WORKBENCH"
    sc.render.resolution_x, sc.render.resolution_y = 960, 600
    sc.render.filepath = args[0]
    bpy.ops.render.render(write_still=True)
