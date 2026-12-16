"""The old town sign by the mountain road (Phase 9), authored in Blender:
  blender -b --factory-startup --python world/scripts/p9/build_sign.py -- assets/models/p9_sign/sign.glb
Origin: on the ground in the middle of the board; the face looks along +Z (OpenGL axes). Materials by name (MountainWorld.cpp)."""
import bpy, bmesh, math, os, sys
from mathutils import Vector, Matrix
OUT = os.path.abspath(sys.argv[sys.argv.index("--") + 1]); bpy.ops.wm.read_factory_settings(use_empty=True)
WM, HM, SIDE, BASE, TH = 3.6, 2.15, 1.72, 0.95, 0.055        # board; BASE = its lower edge above the ground
R = ((WM / 2) ** 2 + (HM - SIDE) ** 2) / (2 * (HM - SIDE)); top = lambda x: math.sqrt(R * R - x * x) - (R - HM)
MAT = {}


def mat(n): return MAT.setdefault(n, bpy.data.materials.get(n) or bpy.data.materials.new(n))


def obj(name, bm, m, smooth=False, bevel=0.0):
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces); me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free(); o = bpy.data.objects.new(name, me); bpy.context.collection.objects.link(o)
    for x in (m if isinstance(m, list) else [m]): me.materials.append(mat(x))
    for p in me.polygons: p.use_smooth = smooth
    if bevel:
        b = o.modifiers.new("b", "BEVEL"); b.width = bevel; b.segments = 2; b.limit_method = "ANGLE"
    return o


# Blender axes here: x right, z up, the face looks along -y (exported as +Z)
def board():
    xs = [-WM / 2 + WM * i / 48 for i in range(49)]; ring = [(-WM / 2, 0.0), (WM / 2, 0.0)] + [(x, top(x)) for x in reversed(xs)]
    bm = bmesh.new(); uv = bm.loops.layers.uv.new("UVMap"); fr = [bm.verts.new((x, -TH, z + BASE)) for x, z in ring]; bk = [bm.verts.new((x, 0, z + BASE)) for x, z in ring]
    f = bm.faces.new(fr); f.material_index = 0; b = bm.faces.new(bk[::-1]); b.material_index = 1
    for i in range(len(ring)): bm.faces.new((fr[i], bk[i], bk[(i + 1) % len(ring)], fr[(i + 1) % len(ring)])).material_index = 1
    for face in bm.faces:
        for l in face.loops: l[uv].uv = ((l.vert.co.x + WM / 2) / WM, (l.vert.co.z - BASE) / HM) if face.material_index == 0 else (l.vert.co.x + l.vert.co.y, l.vert.co.z)
    return obj("board", bm, ["SV9_SignFace", "SV9_SignBack"])


def box(name, c, s, m, bevel=0.008):
    bm = bmesh.new(); uv = bm.loops.layers.uv.new("UVMap"); bmesh.ops.create_cube(bm, size=1.0, matrix=Matrix.Translation(c) @ Matrix.Diagonal((*s, 1)))
    for f in bm.faces:
        n = f.normal; long = max(range(3), key=lambda i: s[i])
        for l in f.loops:
            p = l.vert.co; o = [i for i in range(3) if i != long and abs(n[i]) < 0.5]; l[uv].uv = (p[long], p[o[0]] + 0.31 * n.x + 0.17 * n.y) if o else (p.x, p.y)
    return obj(name, bm, m, False, bevel)


def lathe(name, prof, at, axis, m, n=28):
    """prof: [(radius, height along axis)]"""
    q = Vector((0, 0, 1)).rotation_difference(Vector(axis).normalized()).to_matrix().to_4x4(); M = Matrix.Translation(at) @ q; bm = bmesh.new(); uv = bm.loops.layers.uv.new("UVMap")
    rings = [[bm.verts.new(M @ Vector((r * math.cos(2 * math.pi * k / n), r * math.sin(2 * math.pi * k / n), h))) for k in range(n)] for r, h in prof]
    for a, b in zip(rings, rings[1:]):
        for k in range(n):
            f = bm.faces.new((a[k], a[(k + 1) % n], b[(k + 1) % n], b[k]))
            for l, t in zip(f.loops, ((k, 0), (k + 1, 0), (k + 1, 1), (k, 1))): l[uv].uv = (t[0] / n, t[1])
    return obj(name, bm, m, True)


def tube(name, pts, r, m):
    cu = bpy.data.curves.new(name, "CURVE"); cu.dimensions = "3D"; cu.bevel_depth = r; cu.bevel_resolution = 4; cu.resolution_u = 10; s = cu.splines.new("BEZIER"); s.bezier_points.add(len(pts) - 1)
    for b, p in zip(s.bezier_points, pts): b.co = p; b.handle_left_type = b.handle_right_type = "AUTO"
    o = bpy.data.objects.new(name, cu); bpy.context.collection.objects.link(o); bpy.ops.object.select_all(action="DESELECT"); o.select_set(True); bpy.context.view_layer.objects.active = o; bpy.ops.object.convert(target="MESH")
    o = bpy.context.object; o.data.materials.clear(); o.data.materials.append(mat(m)); return o


board()
for sx in (-1.15, 1.15):                                     # square timber posts behind the board, standing proud of its top
    t = BASE + top(sx) + 0.20; box("post", (sx, 0.10, (t - 0.9) / 2), (0.19, 0.19, t + 0.9), "SV9_SignWood", 0.012)
    box("cap", (sx, 0.10, t + 0.012), (0.205, 0.205, 0.028), "SV9_SignMetal", 0.006)
for z in (BASE + 0.28, BASE + 1.45): box("batten", (0, 0.035, z), (3.2, 0.07, 0.12), "SV9_SignWood", 0.006)
for i, sx in enumerate((-0.72, 0.72)):                         # gooseneck lamps over the top edge
    z0 = BASE + top(sx); aim = Vector((0, 0.34, -1)).normalized(); head = Vector((sx, -0.50, z0 + 0.30))
    tube("neck", [(sx, 0.03, z0 - 0.30), (sx, 0.035, z0 + 0.12), (sx, -0.10, z0 + 0.48), (sx, -0.36, z0 + 0.56), tuple(head - aim * 0.13)], 0.014, "SV9_SignMetal")
    box("bracket", (sx, 0.025, z0 - 0.22), (0.07, 0.05, 0.20), "SV9_SignMetal", 0.004)
    lathe("shade", [(0.0, -0.15), (0.030, -0.15), (0.036, -0.06), (0.055, -0.02), (0.085, 0.04), (0.150, 0.135), (0.158, 0.150), (0.150, 0.150), (0.080, 0.045), (0.045, -0.01), (0.0, -0.012)], head, aim, "SV9_SignMetal")
    lathe("bulb", [(0.0, 0.112), (0.022, 0.105), (0.036, 0.080), (0.036, 0.055), (0.018, 0.020), (0.0, 0.015)], head, aim, "SV9_SignBulb", 16)
    print("LAMP", [round(v, 3) for v in (head.x, head.z, -head.y)], "aim", [round(v, 3) for v in (aim.x, aim.z, -aim.y)])
tube("cable", [(-0.72, 0.04, BASE + 1.7), (-0.2, 0.05, BASE + 1.62), (0.72, 0.04, BASE + 1.7)], 0.008, "SV9_SignMetal"); tube("conduit", [(1.15, 0.215, BASE + 1.9), (1.15, 0.215, 0.6), (1.15, 0.215, -0.5)], 0.013, "SV9_SignMetal")
os.makedirs(os.path.dirname(OUT), exist_ok=True); bpy.ops.export_scene.gltf(filepath=OUT, export_format="GLB", export_apply=True, export_yup=True, export_tangents=False)
print("sign", OUT, sum(len(o.data.polygons) for o in bpy.data.objects if o.type == "MESH"))
