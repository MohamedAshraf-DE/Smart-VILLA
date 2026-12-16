"""Old timber houses, road signs, fence and stone lantern along the mountain road (Phase 10), authored in Blender:
  blender -b --factory-startup --python world/scripts/p10/build_village.py -- assets/models/p10 [preview.png]
Every model stands on y = 0 and looks along +Z (OpenGL). Materials by name (MountainWorld.cpp placeVillage)."""
import bpy, bmesh, math, os, random, sys
from mathutils import Vector, Matrix
ARGS = sys.argv[sys.argv.index("--") + 1:]; OUT = os.path.abspath(ARGS[0]); os.makedirs(OUT, exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
COL = {"SV10_Timber": (.06, .045, .035), "SV10_Plaster": (.55, .52, .45), "SV10_Tile": (.06, .065, .075), "SV10_Paper": (.9, .7, .4), "SV10_Stone": (.2, .2, .18),
       "SV10_Sign": (.6, .5, .1), "SV10_SignMetal": (.3, .3, .3), "SV10_Lantern": (.9, .6, .3), "SV10_Glow": (1, .7, .3), "SV10_Mirror": (.8, .8, .8), "SV10_Orange": (.7, .22, .03), "SV10_Cloth": (.03, .05, .1)}
BM = {}
random.seed(10)


def mat(n):
    m = bpy.data.materials.get(n) or bpy.data.materials.new(n); m.diffuse_color = (*COL[n], 1); return m


def of(m):
    if m not in BM: BM[m] = bmesh.new(); BM[m].loops.layers.uv.new("UVMap")
    return BM[m]


def face(m, pts, uvs=None, smooth=False):
    """pts in OpenGL axes (x right, y up, z towards the road)"""
    bm = of(m); f = bm.faces.new([bm.verts.new((p[0], -p[2], p[1])) for p in pts]); f.smooth = smooth; uv = bm.loops.layers.uv.active
    if uvs is None:
        f.normal_update(); n = f.normal; ax = max(range(3), key=lambda i: abs(n[i]))
        uvs = [(p[2], p[1]) if ax == 0 else (p[0], p[1]) if ax == 1 else (p[0], p[2]) for p in pts]
    for l, t in zip(f.loops, uvs): l[uv].uv = t
    return f


def box(m, a, b, grain=None):
    """Box between corners a and b; grain = axis the texture's planks run along (long side by default)"""
    a, b = [min(u, v) for u, v in zip(a, b)], [max(u, v) for u, v in zip(a, b)]; s = [v - u for u, v in zip(a, b)]
    g = max(range(3), key=lambda i: s[i]) if grain is None else grain; o = random.random() * 5
    c = [(a[0] if i & 1 == 0 else b[0], a[1] if i & 2 == 0 else b[1], a[2] if i & 4 == 0 else b[2]) for i in range(8)]
    for q, ax in (((0, 4, 6, 2), 0), ((1, 3, 7, 5), 0), ((0, 1, 5, 4), 1), ((2, 6, 7, 3), 1), ((0, 2, 3, 1), 2), ((4, 5, 7, 6), 2)):
        r = [i for i in range(3) if i != ax]; u = g if g != ax else r[0]; v = [i for i in r if i != u][0]
        face(m, [c[i] for i in q], [(c[i][v] + o, c[i][u] + o) for i in q])


def rod(m, p0, p1, r, n=10, r1=None):
    p0, p1 = Vector(p0), Vector(p1); t = (p1 - p0).normalized(); u = t.cross(Vector((.3, .1, .95)) if abs(t.z) < .9 else Vector((1, 0, 0))).normalized(); w = t.cross(u); r1 = r if r1 is None else r1
    A = [p0 + (u * math.cos(2 * math.pi * k / n) + w * math.sin(2 * math.pi * k / n)) * r for k in range(n)]; B = [p1 + (u * math.cos(2 * math.pi * k / n) + w * math.sin(2 * math.pi * k / n)) * r1 for k in range(n)]
    for k in range(n): j = (k + 1) % n; face(m, [A[k], A[j], B[j], B[k]], [(k / n, 0), ((k + 1) / n, 0), ((k + 1) / n, 1), (k / n, 1)], True)
    face(m, A[::-1]); face(m, B)


def roof(x0, x1, ye, ze, yr, zr, pitch=.30, course=.27, sag=.05):
    """One slope of pan tiles from the eave (ye, ze) up to the ridge (yr, zr): waves across, steps up the slope"""
    L = math.hypot(yr - ye, zr - ze); rows = max(2, round(L / course)); cols = round((x1 - x0) / pitch); prof = [(0, .0), (.16, .034), (.34, .046), (.5, .030), (.64, .004), (.82, -.006)]
    xs = [(x0 + (c + t) * (x1 - x0) / cols, h) for c in range(cols) for t, h in prof] + [(x1, 0.0)]; up = Vector((0, abs(zr - ze), 0)) / L; up.z = (yr - ye) / L * (1 if ze > zr else -1)
    at = lambda t: Vector((0, ye + (yr - ye) * t - sag * math.sin(math.pi * t), ze + (zr - ze) * t))
    for r in range(rows):
        a, b = at(r / rows), at((r + 1.12) / rows if r < rows - 1 else 1.0); bm = of("SV10_Tile"); uv = bm.loops.layers.uv.active; V = []
        for x, h in xs:
            lo, hi = a + up * (h + .052), b + up * (h + .012); V.append([bm.verts.new((x, -p.z, p.y)) for p in (a + up * (h + .006), lo, hi)])
        for i in range(len(V) - 1):
            for j in (0, 1):
                q = [V[i][j], V[i + 1][j], V[i + 1][j + 1], V[i][j + 1]]; q = q if ze > zr else q[::-1]; f = bm.faces.new(q); f.smooth = j == 1
                for l in f.loops: l[uv].uv = (l.vert.co.x, r * .27 + l.vert.co.z)
    e, t = at(0), at(1); q = [(x0, e.y - .02, e.z), (x0, t.y - .02, t.z), (x1, t.y - .02, t.z), (x1, e.y - .02, e.z)]; face("SV10_Timber", q if ze > zr else q[::-1])       # boards under the tiles
    s = 1 if ze > zr else -1; box("SV10_Timber", (x0, e.y - .13, e.z - .05 * s), (x1, e.y + .0, e.z))                                                              # eave board
    for k in range(int((x1 - x0) / .45) + 1):                                                                                                                # rafters
        x = x0 + .1 + k * (x1 - x0 - .2) / int((x1 - x0) / .45); m = min(1.0, 1.35 / L); p, q_ = at(0), at(m)
        c = [(x + dx, pp.y + dy - .03, pp.z) for pp in (p, q_) for dx, dy in ((-.03, -.09), (.03, -.09), (.03, 0), (-.03, 0))]
        for f in ((0, 1, 5, 4), (1, 2, 6, 5), (3, 0, 4, 7), (0, 3, 2, 1)): face("SV10_Timber", [c[i] for i in (f if s > 0 else f[::-1])])


def gable_roof(W, D, ye, over=.85, side=.7, rise=.50):
    """Gabled roof over a W x D body with the eaves at ye; returns the ridge height"""
    yr = ye + (D / 2 + over) * rise; x = W / 2 + side
    roof(-x, x, ye, D / 2 + over, yr, 0); roof(-x, x, ye, -D / 2 - over, yr, 0)
    for i, (w, h) in enumerate(((.17, .10), (.14, .18), (.11, .26), (.085, .34))): box("SV10_Tile", (-x - .02, yr - .02, -w), (x + .02, yr + h, w))
    rod("SV10_Tile", (-x - .05, yr + .36, 0), (x + .05, yr + .36, 0), .085, 10)
    for s in (-1, 1):
        box("SV10_Tile", (s * (x + .02), yr - .12, -.23), (s * (x + .12), yr + .50, .23)); box("SV10_Tile", (s * (x + .02), yr + .4, -.1), (s * (x + .14), yr + .66, .1))          # ridge end tiles
        for z in (1, -1):                                                                                                                                        # barge boards and edge tiles
            a, b = Vector((s * x, ye - .05, z * (D / 2 + over))), Vector((s * x, yr - .05, 0)); d = Vector((s * .05, 0, 0)); h = Vector((0, .24, 0))
            for p, q in ((a - h, b - h), (a + d - h, b + d - h)): face("SV10_Timber", [p, q, q + h, p + h] if s * z > 0 else [p + h, q + h, q, p])
            face("SV10_Timber", [a - h, a + d - h, b + d - h, b - h]); rod("SV10_Tile", a + Vector((0, .09, 0)), b + Vector((0, .07, 0)), .075, 8)
        g = s * W / 2; face("SV10_Plaster", [(g, ye - .05, D / 2), (g, ye - .05, -D / 2), (g, ye + D / 2 * rise, 0)][::s])                                                    # gable wall with its frame
        box("SV10_Timber", (g, ye - .12, -D / 2), (g + s * .05, ye + .08, D / 2)); box("SV10_Timber", (g, ye, -.07), (g + s * .05, ye + D / 2 * rise, .07))
        box("SV10_Timber", (g, ye + .62, -D / 2 + 1.3), (g + s * .05, ye + .76, D / 2 - 1.3))
    return yr


def lattice(x0, x1, y0, y1, z, step=.09, lit=True, n=None, cross=3):
    face("SV10_Paper" if lit else "SV10_Glow", [(x0, y0, z), (x1, y0, z), (x1, y1, z), (x0, y1, z)], [(0, 0), (1, 0), (1, 1), (0, 1)])
    n = n or max(2, round((x1 - x0) / step))
    for k in range(n + 1): x = x0 + (x1 - x0) * k / n; box("SV10_Timber", (x - .011, y0, z + .004), (x + .011, y1, z + .030))
    for k in range(cross + 2): y = y0 + (y1 - y0) * k / (cross + 1); e = .035 if k in (0, cross + 1) else .011; box("SV10_Timber", (x0, y - e, z + .006), (x1, y + e, z + .036))
    for x in (x0, x1): box("SV10_Timber", (x - .035, y0, z), (x + .035, y1, z + .045))


def body(W, D, y0, y1, bays, front, back="wall"):
    """Post and beam walls; front: one letter a bay: L lattice doors (lit), S slatted window (lit), P plaster, B boards, D open door"""
    zf, zb = D / 2, -D / 2; h = y1 - y0
    for s in (-1, 1): face("SV10_Plaster", [(s * W / 2, y0, s * zb * -1), (s * W / 2, y0, s * zb), (s * W / 2, y1, s * zb), (s * W / 2, y1, s * zb * -1)])
    face("SV10_Plaster", [(W / 2, y0, zb), (-W / 2, y0, zb), (-W / 2, y1, zb), (W / 2, y1, zb)])
    nz = max(2, round(D / 1.82)); P = .07
    for s in (-1, 1):
        for k in range(nz + 1): z = zb + D * k / nz; box("SV10_Timber", (s * (W / 2 - .06), y0, z - P), (s * (W / 2 + .045), y1, z + P))
        for y in (y0, y0 + .95, y1 - .12): box("SV10_Timber", (s * W / 2, y, zb), (s * (W / 2 + .035), y + .11, zf))
        n = round(D / .2)                                                                                                                       # board cladding below the rail
        for k in range(n): a = zb + D * k / n; box("SV10_Timber", (s * W / 2, y0, a + .006), (s * (W / 2 + .022 + .006 * (k % 2)), y0 + .97, a + D / n - .006), 1)
    w = W / len(front)
    for k in range(len(front) + 1): x = -W / 2 + w * k; box("SV10_Timber", (x - P, y0, zf - .06), (x + P, y1, zf + .06)); box("SV10_Timber", (x - P, y0, zb - .05), (x + P, y1, zb + .05))
    for y, t in ((y0 - .02, .12), (y1 - .16, .18)): box("SV10_Timber", (-W / 2, y, zf - .05), (W / 2, y + t, zf + .07)); box("SV10_Timber", (-W / 2, y, zb - .04), (W / 2, y + t, zb + .04))
    for k, c in enumerate(front):
        a, b = -W / 2 + w * k + P, -W / 2 + w * (k + 1) - P; yl = min(y0 + 1.98, y1 - .22)
        if c in "LSPB" and y1 - yl > .35: face("SV10_Plaster", [(a, yl, zf), (b, yl, zf), (b, y1, zf), (a, y1, zf)]); box("SV10_Timber", (a, yl, zf - .04), (b, yl + .11, zf + .05))
        if c == "L": m = (a + b) / 2; lattice(a, m, y0 + .1, yl, zf - .01, .1); lattice(m, b, y0 + .1, yl, zf - .045, .1)
        elif c == "S":
            face("SV10_Plaster", [(a, y0, zf), (b, y0, zf), (b, y0 + .75, zf), (a, y0 + .75, zf)]); box("SV10_Timber", (a, y0 + .68, zf - .03), (b, y0 + .78, zf + .07)); lattice(a, b, y0 + .78, yl, zf - .02, .075, cross=1)
        elif c in "PB":
            face("SV10_Plaster", [(a, y0, zf), (b, y0, zf), (b, yl, zf), (a, yl, zf)]); n = round((b - a) / .18)
            for i in range(n if c == "B" else 0): u = a + (b - a) * i / n; box("SV10_Timber", (u + .005, y0, zf), (u + (b - a) / n - .005, yl, zf + .02 + .006 * (i % 2)), 1)


def lantern(x, y, z, r=.16, h=.42):
    """Paper lantern: cell 10 of the sign atlas twice round it"""
    n, rows = 20, 8; prof = [(r * (.62 + .38 * math.sin(math.pi * (.14 + .72 * k / rows))), y - h * k / rows) for k in range(rows + 1)]
    uv = lambda i, k: (.5 + .25 * ((2 * i / n) % 1.0001 if i < n else 1), .25 + .25 * (1 - k / rows))
    for k in range(rows):
        for i in range(n):
            q = [(i, k + 1), (i + 1, k + 1), (i + 1, k), (i, k)]; t = [uv(a, b) for a, b in q]
            if t[1][0] < t[0][0]: t[1] = (.75, t[1][1]); t[2] = (.75, t[2][1])
            face("SV10_Lantern", [(x + prof[b][0] * math.sin(2 * math.pi * a / n), prof[b][1], z + prof[b][0] * math.cos(2 * math.pi * a / n)) for a, b in q], t, True)
    for yy in (y + .02, y - h - .025): rod("SV10_Timber", (x, yy - .02, z), (x, yy + .02, z), r * .64, 14)
    rod("SV10_SignMetal", (x, y, z), (x, y + .3, z), .006, 5)


def base(W, D, h=.42):
    box("SV10_Stone", (-W / 2 - .12, -1.0, -D / 2 - .12), (W / 2 + .12, h, D / 2 + .12), 0)


def veranda(x0, x1, zf, y, depth=.95):
    n = round(depth / .16)
    for k in range(n): a = zf + .06 + depth * k / n; box("SV10_Timber", (x0, y - .04, a + .004), (x1, y, a + depth / n - .004))
    for k in range(round((x1 - x0) / 1.8) + 1): x = x0 + .08 + k * (x1 - x0 - .16) / round((x1 - x0) / 1.8); box("SV10_Timber", (x - .05, -.6, zf + depth - .06), (x + .05, y - .04, zf + depth + .04))
    box("SV10_Timber", (x0, y - .16, zf + depth - .05), (x1, y - .04, zf + depth + .03)); box("SV10_Stone", (-.5 + (x0 + x1) / 2, -.6, zf + depth + .12), (.5 + (x0 + x1) / 2, .2, zf + depth + .62), 0)


def pent(x0, x1, ye, zo, yt, zi):
    roof(x0, x1, ye, zo, yt, zi, sag=.02); box("SV10_Tile", (x0, yt - .02, zi - .02), (x1, yt + .11, zi + .10))
    for x in (x0, x1): rod("SV10_Tile", (x, ye + .08, zo), (x, yt + .07, zi), .07, 8)


def flush(name, double=()):
    tris = 0
    for m, bm in BM.items():
        if m not in double: pass
        bm.normal_update(); me = bpy.data.meshes.new(name + "_" + m); bm.to_mesh(me); tris += sum(len(p.vertices) - 2 for p in me.polygons); bm.free()
        o = bpy.data.objects.new(name + "_" + m, me); bpy.context.collection.objects.link(o); me.materials.append(mat(m))
    BM.clear(); bpy.ops.object.select_all(action="DESELECT"); sel = [o for o in bpy.data.objects if o.name.startswith(name + "_")]
    for o in sel: o.select_set(True)
    bpy.ops.export_scene.gltf(filepath=os.path.join(OUT, name + ".glb"), export_format="GLB", use_selection=True, export_yup=True, export_tangents=False); print("MODEL", name, tris)
    return sel


SHOW = []
# ---- house_a: the tea house: one storey, veranda, pent roof, curtain and lanterns
W, D = 10.0, 6.2; base(W, D); body(W, D, .42, 3.15, 0, "SLDLLP"[0:6].replace("D", "L")); gable_roof(W, D, 3.2)
veranda(-3.3, 3.3, D / 2, .42); pent(-W / 2 - .3, W / 2 + .3, 2.42, D / 2 + 1.35, 2.82, D / 2 + .05)
for x in (-4.9, -1.65, 1.65, 4.9): box("SV10_Timber", (x - .055, -.5, D / 2 + 1.1), (x + .055, 2.46, D / 2 + 1.21))
box("SV10_Timber", (-5.0, 2.30, D / 2 + 1.09), (5.0, 2.43, D / 2 + 1.22))
for i in range(3):                                                   # split curtain over the entrance (cell 9)
    a, b = -2.35 + i * .56, -2.35 + (i + 1) * .56 - .02; z = D / 2 + .12; u0, u1 = .25 + .25 * i / 3, .25 + .25 * (i + 1) / 3; q = [(a, 1.62, z + .03), (b, 1.62, z + .01), (b, 2.28, z), (a, 2.28, z)]; t = [(u0, .25), (u1, .25), (u1, .5), (u0, .5)]
    face("SV10_Cloth", q, t); face("SV10_Cloth", [(p[0], p[1], p[2] - .004) for p in q[::-1]], t[::-1])
for x in (-3.3, 0.0, 3.3): lantern(x, 2.05, D / 2 + 1.0)
box("SV10_Timber", (2.6, .42, D / 2 + .35), (4.4, .80, D / 2 + .75)); SHOW.append(flush("house_a"))
# ---- house_b: the old inn: two storeys, lit windows above, balcony rail
W, D = 9.1, 6.0; base(W, D); body(W, D, .42, 3.0, 0, "BLLSP"); body(W - .02, D - .02, 3.0, 5.35, 0, "SLLSS"); gable_roof(W, D, 5.4, .9, .75, .48)
pent(-W / 2 - .45, W / 2 + .45, 2.55, D / 2 + 1.25, 3.05, D / 2 + .05); pent_z = D / 2 + .75
for k in range(34): x = -W / 2 + .1 + k * (W - .2) / 33; box("SV10_Timber", (x - .014, 3.02, pent_z - .56), (x + .014, 3.62, pent_z - .53))
for y in (3.10, 3.62): box("SV10_Timber", (-W / 2, y, pent_z - .58), (W / 2, y + .06, pent_z - .51))
for x in (-W / 2 + .1, W / 2 - .1): box("SV10_Timber", (x - .04, 3.0, pent_z - .9), (x + .04, 3.75, pent_z - .5))
for x in (-2.75, .9): lantern(x, 2.3, D / 2 + .95, .2, .55)
SHOW.append(flush("house_b"))
# ---- house_c: the farmhouse with a lean-to shed
W, D = 8.2, 6.6; base(W, D); body(W, D, .42, 3.0, 0, "BSLLP"); gable_roof(W, D, 3.05, .95, .6, .62); veranda(-1.5, 3.2, D / 2, .42, .8); lantern(-1.6, 2.2, D / 2 + .45, .14, .36)
for k in range(5):                                                     # stacked firewood by the wall
    for i in range(15 - k): rod("SV10_Timber", (-3.95 + i * .15 + k * .07, .08 + k * .135, D / 2 + .2), (-3.95 + i * .15 + k * .07, .08 + k * .135, D / 2 + .62), .07, 7)
SHOW.append(flush("house_c"))


# ---- road signs: face geometry cut to the sign's outline, plain back, steel post
def sign(name, cell, shape, size, y, span=(1, 1), two=False, post=None, flip=None):
    uv = lambda u, v: ((cell % 4 + u * span[0]) / 4, 1 - (cell // 4 + (1 - v) * span[1]) / 4); w, h = size
    if shape == "disc": o = [(.5 + .5 * math.cos(2 * math.pi * k / 36), .5 + .5 * math.sin(2 * math.pi * k / 36)) for k in range(36)]
    elif shape == "diamond": o = [(.5, 0.02), (.98, .5), (.5, .98), (.02, .5)]
    else: o = [(0, 0), (1, 0), (1, 1), (0, 1)]
    P_ = [((u - .5) * w, y + v * h, 0) for u, v in o]; face("SV10_Sign", [(a, b, .05) for a, b, _ in P_], [uv(.015 + .97 * u, .015 + .97 * v) for u, v in o])
    face("SV10_SignMetal", [(a, b, .038) for a, b, _ in P_][::-1]); n = len(P_)
    for i in range(n): a, b = P_[i], P_[(i + 1) % n]; face("SV10_SignMetal", [(a[0], a[1], .038), (b[0], b[1], .038), (b[0], b[1], .05), (a[0], a[1], .05)])
    for x in (post or (0.0,)): rod("SV10_SignMetal", (x, -.7, 0), (x, y + h * (.8 if shape != "disc" else .7), 0), .030, 10)
    SHOW.append(flush(name))


sign("sign_right", 0, "diamond", (.95, .95), 1.55); sign("sign_left", 1, "diamond", (.95, .95), 1.55); sign("sign_chevron_left", 2, "rect", (.60, .60), .95); sign("sign_chevron_right", 3, "rect", (.60, .60), .95)
sign("sign_slippery", 4, "diamond", (.95, .95), 1.55); sign("sign_40", 5, "disc", (.66, .66), 1.75); sign("sign_place", 6, "rect", (2.6, 1.3), 1.9, (2, 1), post=(-.8, .8)); sign("sign_animals", 11, "diamond", (.95, .95), 1.55)
# bridge name: a stone pillar with the carved name
box("SV10_Stone", (-.28, -.8, -.28), (.28, 1.55, .28), 1); box("SV10_Stone", (-.34, 1.55, -.34), (.34, 1.68, .34), 0); face("SV10_Sign", [(-.19, .45, .285), (.19, .45, .285), (.19, 1.45, .285), (-.19, 1.45, .285)], [(.02, .01), (.23, .01), (.23, .49), (.02, .49)]); SHOW.append(flush("sign_bridge"))
# curve mirror: orange post, hood, convex mirror
rod("SV10_Orange", (0, -.7, 0), (0, 2.75, 0), .045, 12); R = .40; n, rings = 28, 6; cy, cz = 2.45, .12
for k in range(rings):
    for i in range(n):
        p = lambda r, a: (R * r * math.sin(2 * math.pi * a / n), cy + R * r * math.cos(2 * math.pi * a / n), cz + .07 * (1 - r * r)); q = [p((k + 1) / rings, i + 1), p((k + 1) / rings, i), p(k / rings, i), p(k / rings, i + 1)]
        face("SV10_Mirror", q if k else q[:3], None, True)
for i in range(n):
    a, b = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n; e = lambda t, r, z: (r * math.sin(t), cy + r * math.cos(t), z); up = math.cos((a + b) / 2) > .15
    for r0, z0, r1, z1 in ((R, cz, R + .035, cz + .02), (R + .035, cz + .02, R + .035, cz - .05), (R + .035, cz - .05, 0, cz - .09)): face("SV10_Orange", [e(a, r0, z0), e(b, r0, z0), e(b, r1, z1), e(a, r1, z1)] if r1 else [e(a, r0, z0), e(b, r0, z0), (0, cy, z1)])
    if up: face("SV10_Orange", [e(a, R + .03, cz), e(b, R + .03, cz), e(b, R + .06, cz + .2), e(a, R + .06, cz + .2)]); face("SV10_Orange", [e(a, R + .06, cz + .2), e(b, R + .06, cz + .2), e(b, R + .03, cz), e(a, R + .03, cz)])
SHOW.append(flush("curve_mirror"))
# ---- 1.82 m of old board fence; a stone lantern
for x in (-.91,): box("SV10_Timber", (x - .05, -.6, -.05), (x + .05, 1.18, .05))
for y in (.28, .62, .96): box("SV10_Timber", (-.91, y, .05), (.95, y + .16, .075))
box("SV10_Timber", (-.96, 1.17, -.07), (.91, 1.21, .09)); SHOW.append(flush("fence"))
S_ = "SV10_Stone"; box(S_, (-.30, -.3, -.30), (.30, .14, .30)); rod(S_, (0, .14, 0), (0, .95, 0), .12, 14, .10); box(S_, (-.22, .95, -.22), (.22, 1.07, .22))
for x in (-1, 1):
    for z in (-1, 1): box(S_, (x * .17, 1.07, z * .17), (x * .11, 1.36, z * .11))
box("SV10_Glow", (-.10, 1.08, -.10), (.10, 1.35, .10)); box(S_, (-.2, 1.36, -.2), (.2, 1.40, .2))
for i in range(4): c = [(-.36, -.36), (.36, -.36), (.36, .36), (-.36, .36)]; a, b = c[i], c[(i + 1) % 4]; face(S_, [(b[0], 1.42, b[1]), (a[0], 1.42, a[1]), (0, 1.74, 0)]); face(S_, [(a[0], 1.36, a[1]), (b[0], 1.36, b[1]), (b[0], 1.42, b[1]), (a[0], 1.42, a[1])][::-1])
face(S_, [(-.36, 1.36, -.36), (.36, 1.36, -.36), (.36, 1.36, .36), (-.36, 1.36, .36)]); rod(S_, (0, 1.68, 0), (0, 1.86, 0), .07, 10, .03); SHOW.append(flush("stone_lantern"))
if len(ARGS) > 1:                                                        # contact sheet
    xs = [-13, 0, 12] + [-9 + 2.1 * i for i in range(len(SHOW) - 3)]
    for i, sel in enumerate(SHOW):
        for o in sel: o.location = (xs[i], 0 if i < 3 else -9, 0)
    sc = bpy.context.scene; sc.render.engine = "BLENDER_WORKBENCH"; sc.display.shading.light = "STUDIO"; sc.display.shading.color_type = "MATERIAL"; sc.display.shading.show_cavity = True; sc.display.shading.show_backface_culling = True
    cam = bpy.data.objects.new("c", bpy.data.cameras.new("c")); bpy.context.collection.objects.link(cam); sc.camera = cam; cam.location = (7, -31, 8); cam.rotation_euler = (Vector((0, 0, 2)) - cam.location).to_track_quat("-Z", "Y").to_euler(); cam.data.lens = 34
    sc.render.resolution_x, sc.render.resolution_y = 2000, 1000; sc.render.filepath = os.path.abspath(ARGS[1]); bpy.ops.render.render(write_still=True)
