"""Phase 8.4: cabin parts for the Mercedes-AMG GT 63's procedural cockpit (src/showcase/CarCockpit.cpp).

  blender -b --factory-startup --python tools/blender/build_cabin_parts.py

Writes assets/models/car_cabin/ (and re-exports the BlenderKit sport seat there, see seat()):
  steering_wheel.glb   AMG-style flat-bottomed sports wheel in the steering column's frame
                       (glTF: x = the driver's right, y = up the rim, z = towards the driver;
                       origin = the rim centre). Rim with a varying cross-section (round at
                       the top, thicker oval grips with thumb rests at 9 and 3 o'clock,
                       flattened at the bottom), two side spokes with touch-control pads,
                       twin lower spokes, a domed airbag hub with a plain round badge, and
                       aluminium shift paddles behind the rim.
  mirror.glb           frameless rear-view mirror (auto-dimming glass in a thin black
                       housing) with its stem, origin at the glass centre, facing +z (driver)
  vent.glb             round "turbine" air vent: chrome bezel, ribbed cone, centre boss,
                       origin at the face centre, facing +z

Every object is smooth and UV-mapped in metres (u along the part, v around it) so the
engine's leather grain (Poly Haven leather_white normal / roughness maps) tiles at its real
scale. Materials are only named here (sw_*); the engine assigns its own PBR materials by name.
Blender axes (Z up) -> glTF (Y up): glTF (x, y, z) = Blender (x, z, -y), so the driver is at
Blender -Y.
"""
import math, os
import bpy, bmesh
from mathutils import Vector, Matrix

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT = os.path.join(ROOT, "assets", "models", "car_cabin")
os.makedirs(OUT, exist_ok=True)


def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def mat(name):
    m = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    return m


def orient(bm, centre=None, facing=None):
    """Explicit face orientation (the engine culls back faces): away from 'centre', or along
    the 'facing' direction for a flat part. recalc_face_normals guesses wrong on open shells."""
    bm.normal_update()
    for f in bm.faces:
        want = facing if facing is not None else (f.calc_center_median() - centre)
        if f.normal.dot(want) < 0:
            f.normal_flip()
    bm.normal_update()


def obj_from_bm(name, bm, mats):
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    for m in mats:
        me.materials.append(mat(m))
    o = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(o)
    for p in me.polygons:
        p.use_smooth = True
    return o


def sweep(bm, uv, centre, frames, section, mat_of=None, closed=True):
    """Sweeps a cross-section along a path. centre[i] = point, frames[i] = (n, b) unit vectors
    spanning the section plane, section(i, k, K) -> (a, c) offsets along n and b. Returns ring
    vertex lists. UV: u = arc length (m), v = section perimeter (m)."""
    N = len(centre)
    K = 28
    rings = []
    for i in range(N):
        n, b = frames[i]
        ring = []
        for k in range(K):
            a, c = section(i, k, K)
            ring.append(bm.verts.new(centre[i] + n * a + b * c))
        rings.append(ring)
    bm.verts.ensure_lookup_table()
    arc = [0.0]
    for i in range(1, N):
        arc.append(arc[-1] + (centre[i] - centre[i - 1]).length)
    if closed:
        arc.append(arc[-1] + (centre[0] - centre[-1]).length)
    per = []
    for i in range(N):
        s = [0.0]
        for k in range(1, K + 1):
            s.append(s[-1] + (rings[i][k % K].co - rings[i][k - 1].co).length)
        per.append(s)
    segs = N if closed else N - 1
    for i in range(segs):
        i1 = (i + 1) % N
        for k in range(K):
            k1 = (k + 1) % K
            f = bm.faces.new((rings[i][k], rings[i1][k], rings[i1][k1], rings[i][k1]))
            f.material_index = mat_of(i) if mat_of else 0
            u0, u1 = arc[i], arc[i + 1]
            for loop, (uu, vv) in zip(f.loops, ((u0, per[i][k]), (u1, per[i1][k]), (u1, per[i1][k + 1]), (u0, per[i][k + 1]))):
                loop[uv].uv = (uu, vv)
    return rings


# ------------------------------------------------------------------------------------ wheel
def steering_wheel():
    reset()
    R = 0.186                     # rim centre-line radius (top and sides)
    FLAT = -0.150                 # flat bottom (centre line)
    bm = bmesh.new()
    uv = bm.loops.layers.uv.new("UVMap")
    # centre line in the rim plane (Blender X right, Z up), clockwise from 12 o'clock as the
    # driver sees it; the flat bottom is blended in with rounded corners
    N = 220
    pts, tang = [], []
    for i in range(N):
        th = 2 * math.pi * i / N                       # 0 = 12 o'clock, pi/2 = 3 o'clock
        x, z = R * math.sin(th), max(R * math.cos(th), FLAT)   # the chord: a flat bottom
        pts.append(Vector((x, 0.0, z)))
    # smooth the polyline (removes the kink where the flat chord starts)
    for _ in range(12):
        pts = [(pts[i - 1] + pts[i] * 2 + pts[(i + 1) % N]) / 4 for i in range(N)]
    frames = []
    for i in range(N):
        t = (pts[(i + 1) % N] - pts[i - 1]).normalized()
        out = t.cross(Vector((0, -1, 0))).normalized()     # in-plane, away from the centre
        if out.dot(pts[i]) < 0:
            out = -out
        frames.append((out, Vector((0, -1, 0))))           # (radial, towards the driver)

    def grip(i):                                            # 0 .. 1 at 9 and 3 o'clock grips
        th = (i / N) * 2 * math.pi
        d = min(abs(math.sin(th)) - 0.0, 1.0)
        return max(0.0, (d - 0.70) / 0.30) if math.cos(th) > -0.55 else 0.0

    def bottom(i):
        th = (i / N) * 2 * math.pi
        return max(0.0, (-math.cos(th) - 0.78) / 0.22)

    def section(i, k, K):
        ph = 2 * math.pi * k / K
        g, b = grip(i), bottom(i)
        rr = 0.0150 + 0.0018 * g - 0.0012 * b             # radial half thickness
        rd = 0.0172 + 0.0042 * g - 0.0020 * b             # depth half thickness (front-back)
        # thumb rests: a bulge on the inner front edge at the grips
        bump = 0.0045 * g * max(0.0, math.cos(ph - math.radians(215))) ** 6
        # slightly flattened back face, fuller front (driver side)
        c = math.sin(ph) * rd * (1.0 if math.sin(ph) > 0 else 0.85)
        a = math.cos(ph) * rr
        a -= bump * 0.6
        c += bump
        return a, c

    def mat_of(i):
        if grip(i) > 0.15:
            return 1                                        # perforated leather
        if bottom(i) > 0.3:
            return 2                                        # carbon-look flat bottom
        return 0

    rings = sweep(bm, uv, pts, frames, section, mat_of)
    o = obj_from_bm("rim", bm, ["sw_leather", "sw_leather_perforated", "sw_carbon"])

    # ---- hub (airbag cover): a superellipsoid pillow - a rounded-rectangle face (exponent
    # 0.45) that falls off softly towards its edges (0.7), driver side at -Y
    bm = bmesh.new()
    uv = bm.loops.layers.uv.new("UVMap")
    A, B, C = 0.066, 0.024, 0.052          # half width, half depth, half height
    e_face, e_depth = 0.42, 0.72
    def sgn_pow(x, e):
        return math.copysign(abs(x) ** e, x)
    NU, NV = 64, 24
    rows = []
    for j in range(NV + 1):
        v = -math.pi / 2 + math.pi * j / NV            # -pi/2 back .. +pi/2 front
        row = []
        for i in range(NU):
            u = 2 * math.pi * i / NU
            cx = sgn_pow(math.cos(v), e_depth) * sgn_pow(math.cos(u), e_face)
            cz = sgn_pow(math.cos(v), e_depth) * sgn_pow(math.sin(u), e_face)
            cy = sgn_pow(math.sin(v), e_depth)
            row.append(bm.verts.new((A * cx, -0.004 - B * cy, C * cz - 0.006)))
        rows.append(row)
    for j in range(NV):
        for i in range(NU):
            vs = (rows[j][i], rows[j][(i + 1) % NU], rows[j + 1][(i + 1) % NU], rows[j + 1][i])
            if len({v.index for v in vs}) < 4 and False:
                continue
            try:
                f = bm.faces.new(vs)
            except ValueError:
                continue
            for loop in f.loops:
                loop[uv].uv = (loop.vert.co.x, loop.vert.co.z)
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-6)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    obj_from_bm("hub", bm, ["sw_leather"])

    # ---- spokes: smooth tapered arms from the hub to the rim
    def arm(name, p0, p1, w0, w1, t0, t1, material, droop=0.0):
        bm = bmesh.new()
        uv = bm.loops.layers.uv.new("UVMap")
        M = 24
        centre, frames = [], []
        d = (p1 - p0)
        side = d.normalized().cross(Vector((0, -1, 0))).normalized()
        for i in range(M + 1):
            t = i / M
            p = p0.lerp(p1, t) + Vector((0, -droop * math.sin(math.pi * t), 0))
            centre.append(p)
            frames.append((side, Vector((0, -1, 0))))

        def sec(i, k, K):
            t = i / M
            w = w0 + (w1 - w0) * (t * t * (3 - 2 * t))
            th = t0 + (t1 - t0) * t
            ph = 2 * math.pi * k / K
            sx = math.copysign(abs(math.cos(ph)) ** 0.55, math.cos(ph))
            sy = math.copysign(abs(math.sin(ph)) ** 0.75, math.sin(ph))
            return sx * w, sy * th

        sweep(bm, uv, centre, frames, sec, closed=False)
        # caps
        bm.verts.ensure_lookup_table()
        K = 28
        for base in (0, M * K):
            vs = [bm.verts[base + k] for k in range(K)]
            try:
                bm.faces.new(vs if base else list(reversed(vs)))
            except ValueError:
                pass
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
        return obj_from_bm(name, bm, [material])

    for s in (1, -1):
        # side spokes: wide and flat, carrying the touch pads; meet the rim at 3 / 9 o'clock,
        # slightly below the centre (as on the real wheel)
        arm("spoke_side_%s" % ("r" if s > 0 else "l"), Vector((s * 0.060, -0.006, -0.010)), Vector((s * 0.176, 0.004, -0.022)),
            0.032, 0.020, 0.0110, 0.0095, "sw_leather", droop=0.004)
        # twin lower spokes, dark brushed metal (silver ones read as two bars across the cluster)
        arm("spoke_low_%s" % ("r" if s > 0 else "l"), Vector((s * 0.020, -0.002, -0.055)), Vector((s * 0.028, 0.002, -0.146)),
            0.0075, 0.0065, 0.0070, 0.0060, "sw_chrome_dark")
    # touch-control pads (gloss black, proud of the spoke's front face) in thin satin frames
    for s_ in (1, -1):
        for nm, y, sc, m_ in (("padframe", -0.0205, (0.050, 0.003, 0.030), "sw_chrome_dark"), ("pad", -0.0222, (0.044, 0.003, 0.024), "sw_pad")):
            bpy.ops.mesh.primitive_cube_add(size=1, location=(s_ * 0.112, y, -0.014))
            o_ = bpy.context.object
            o_.name = "%s_%s" % (nm, "r" if s_ > 0 else "l")
            o_.scale = sc
            o_.rotation_euler = (0, s_ * math.radians(4), 0)
            bpy.ops.object.transform_apply(scale=True)
            o_.data.materials.append(mat(m_))
            bev = o_.modifiers.new("b", "BEVEL"); bev.width = 0.0012; bev.segments = 3
        # shift paddles behind the rim at 3 / 9 o'clock (towards the dash, Blender +Y)
        bpy.ops.mesh.primitive_cube_add(size=1, location=(s_ * 0.150, 0.030, 0.004))
        pd = bpy.context.object
        pd.name = "paddle_%s" % ("r" if s_ > 0 else "l")
        pd.scale = (0.030, 0.004, 0.066)
        bpy.ops.object.transform_apply(scale=True)
        pd.rotation_euler = (0, s_ * math.radians(-8), 0)
        pd.data.materials.append(mat("sw_carbon"))
        bev = pd.modifiers.new("b", "BEVEL"); bev.width = 0.010; bev.segments = 5
    # badge: a plain round emblem (no logo), proud of the dome
    bpy.ops.mesh.primitive_cylinder_add(vertices=48, radius=0.0135, depth=0.003, location=(0, -0.0285, 0.006), rotation=(math.pi / 2, 0, 0))
    bd = bpy.context.object
    bd.name = "badge"
    bd.data.materials.append(mat("sw_badge"))
    bev = bd.modifiers.new("b", "BEVEL"); bev.width = 0.0009; bev.segments = 3
    # hub back cover (the shroud behind the spokes, towards the column)
    bpy.ops.mesh.primitive_cylinder_add(vertices=48, radius=0.050, depth=0.040, location=(0, 0.030, -0.006), rotation=(math.pi / 2, 0, 0))
    bk = bpy.context.object
    bk.name = "hub_back"
    bk.data.materials.append(mat("sw_piano"))
    bev = bk.modifiers.new("b", "BEVEL"); bev.width = 0.008; bev.segments = 4
    export("steering_wheel.glb")


# ------------------------------------------------------------------------------------ mirror
def mirror():
    reset()
    bm = bmesh.new()
    uv = bm.loops.layers.uv.new("UVMap")
    W, H, D = 0.125, 0.034, 0.018
    cols, rows = 64, 10
    rings = []
    for r in range(rows + 1):
        v = r / rows
        ring = []
        for c in range(cols):
            ph = 2 * math.pi * c / cols
            ex = 5.0
            cx = math.copysign(abs(math.cos(ph)) ** (2 / ex), math.cos(ph))
            cz = math.copysign(abs(math.sin(ph)) ** (2 / ex), math.sin(ph))
            s = 1.0 - 0.18 * v ** 2
            y = D * (v ** 0.8)                               # housing bulges away from the driver (+Y)
            ring.append(bm.verts.new((W * cx * s, y, H * cz * s * (1.0 - 0.1 * v))))
        rings.append(ring)
    back = bm.verts.new((0, D * 1.05, 0))
    for r in range(rows):
        for c in range(cols):
            f = bm.faces.new((rings[r][c], rings[r + 1][c], rings[r + 1][(c + 1) % cols], rings[r][(c + 1) % cols]))
            for loop in f.loops:
                loop[uv].uv = (loop.vert.co.x, loop.vert.co.z)
    for c in range(cols):
        bm.faces.new((rings[rows][c], back, rings[rows][(c + 1) % cols]))
    orient(bm, centre=Vector((0, -0.004, 0)))
    obj_from_bm("housing", bm, ["sw_piano"])
    # glass: the front face, inset 1.5 mm (frameless look: only a thin dark edge shows)
    bm = bmesh.new()
    uv = bm.loops.layers.uv.new("UVMap")
    vs = []
    for c in range(cols):
        ph = 2 * math.pi * c / cols
        cx = math.copysign(abs(math.cos(ph)) ** 0.4, math.cos(ph))
        cz = math.copysign(abs(math.sin(ph)) ** 0.4, math.sin(ph))
        vs.append(bm.verts.new(((W - 0.0025) * cx, -0.0008, (H - 0.0025) * cz)))
    f = bm.faces.new(list(reversed(vs)))
    for loop in f.loops:
        loop[uv].uv = (loop.vert.co.x / (2 * W) + 0.5, loop.vert.co.z / (2 * H) + 0.5)
    orient(bm, facing=Vector((0, -1, 0)))
    obj_from_bm("glass", bm, ["sw_mirror_glass"])
    # stem to the windscreen (up and forward) and the rain-sensor cover it hangs from
    bpy.ops.mesh.primitive_cylinder_add(vertices=24, radius=0.0075, depth=0.060, location=(0, 0.028, 0.042), rotation=(math.radians(-30), 0, 0))
    st = bpy.context.object
    st.name = "stem"
    st.data.materials.append(mat("sw_piano"))
    bpy.ops.mesh.primitive_cube_add(size=1, location=(0, 0.052, 0.074))
    cv = bpy.context.object
    cv.name = "sensor_cover"
    cv.scale = (0.080, 0.050, 0.020)
    cv.data.materials.append(mat("sw_piano"))
    bev = cv.modifiers.new("b", "BEVEL"); bev.width = 0.008; bev.segments = 4
    export("mirror.glb")


# ------------------------------------------------------------------------------------ vent
def vent():
    reset()
    Rb = 0.034
    # chrome bezel: a torus-like ring
    bpy.ops.mesh.primitive_torus_add(major_radius=Rb, minor_radius=0.0045, major_segments=64, minor_segments=16,
                                     location=(0, 0, 0), rotation=(math.pi / 2, 0, 0))
    bz = bpy.context.object
    bz.name = "bezel"
    bz.data.materials.append(mat("sw_chrome"))
    # throat (dark cylinder going into the dash)
    bpy.ops.mesh.primitive_cylinder_add(vertices=48, radius=Rb - 0.002, depth=0.04, location=(0, 0.022, 0), rotation=(math.pi / 2, 0, 0), end_fill_type="NOTHING")
    th = bpy.context.object
    th.name = "throat"
    th.data.materials.append(mat("sw_vent_dark"))
    # turbine blades: thin twisted fins around a centre boss
    for k in range(10):
        a = 2 * math.pi * k / 10
        bpy.ops.mesh.primitive_cube_add(size=1, location=(math.sin(a) * 0.016, 0.006, math.cos(a) * 0.016),
                                        rotation=(0, -a, 0))
        b = bpy.context.object
        b.scale = (0.0012, 0.010, 0.026)
        b.rotation_euler = (math.radians(35) * math.cos(a), -a, math.radians(35) * math.sin(a))
        b.data.materials.append(mat("sw_chrome_dark"))
    bpy.ops.mesh.primitive_uv_sphere_add(segments=32, ring_count=16, radius=0.009, location=(0, 0.002, 0))
    bs = bpy.context.object
    bs.name = "boss"
    bs.scale = (1, 0.6, 1)
    bs.data.materials.append(mat("sw_chrome"))
    export("vent.glb")


def export(name):
    for o in bpy.context.scene.objects:
        o.select_set(o.type == "MESH")
        if o.type == "MESH":
            for p in o.data.polygons:
                p.use_smooth = True
    bpy.ops.export_scene.gltf(filepath=os.path.join(OUT, name), export_format="GLB", use_selection=True,
                              export_apply=True, export_yup=True, export_materials="EXPORT")
    print("wrote", os.path.join(OUT, name), sum(len(o.data.polygons) for o in bpy.context.scene.objects if o.type == "MESH"), "faces")


def seat():
    """The sport bucket from BlenderKit (tools/blenderkit.py fetch 76b5b0c5-... sports_seat) is
    Draco-compressed, which the engine's importer (Assimp) cannot read: re-exported as plain glTF."""
    src = os.path.join(ROOT, "assets", "downloads", "blenderkit", "sports_seat", "sports_seat.glb")
    if not os.path.exists(src):
        print("sports seat not downloaded (python -I tools/blenderkit.py fetch 76b5b0c5-faf8-450b-ac36-e3ad81f0e1a7 sports_seat)")
        return
    reset()
    bpy.ops.import_scene.gltf(filepath=src)
    # 117k triangles is a showroom model: two of them in every shadow pass cost ~0.3 ms. The baked
    # normal maps carry the stitching and the perforation, so the meshes take a decimation well.
    for o in bpy.context.scene.objects:
        if o.type == "MESH" and len(o.data.polygons) > 3000:
            dm = o.modifiers.new("decimate", "DECIMATE")
            dm.ratio = max(0.1, 3000.0 / len(o.data.polygons))
    bpy.ops.export_scene.gltf(filepath=os.path.join(OUT, "sports_seat.glb"), export_format="GLB", export_draco_mesh_compression_enable=False, export_image_format="JPEG", export_jpeg_quality=92,
                              export_apply=True, export_yup=True)
    print("wrote", os.path.join(OUT, "sports_seat.glb"))


steering_wheel()
mirror()
vent()
seat()
