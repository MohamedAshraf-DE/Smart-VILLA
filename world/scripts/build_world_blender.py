"""Phase 8: build the mountain road in Blender with MRoadGen + the Smart Villa extensions, and
export it for the engine.

  blender -b world/blender/MRoadGen_SmartVilla_work.blend --factory-startup --python world/scripts/build_world_blender.py -- [--save] [--preview DIR]

Reads world/export/centerline.json (design_world.py). Builds, in the collection SV8_World:

  SV8_Centerline     the design centreline as points with attributes (bank_left, crown, left, s)
  MRoadGenerator     MRoadGen's generator fed with the centreline (every 2 m, Raycast off: the
                     vertical profile comes from the design); vertex groups choose the solid
                     (no-passing) centre line in the bends. Followed by the new modifier
                     SV8_Superelevation (a Geometry Nodes group added to MRoadGen): MRoadGen builds
                     a level cross-section, this tilts it by the design's superelevation / crown,
                     sampled from SV8_Centerline (Sample Nearest -> Sample Index -> Set Position).
  SV8_Junction       asphalt pad with kerb-radius fillets joining the estate loop road
  SV8_Plaza          the viewpoint / turnaround at the top, with parking bays
  SV8_Ditch_*        concrete U-ditches on the cut side
  SV8_Wall_*         retaining walls (concrete, coping) where the cut exceeds 3.5 m
  SV8_Guardrail_*    W-beam guardrails (MRoadGen's GuardrailProfile swept on the design offsets,
                     posts every 2 m, rounded end pieces; never over a U-ditch)
  SV8_Pole*          the distribution line: poles on level verge sites with concrete footings,
                     crossing the road where one verge is walled, cables with ground clearance

Exports (world/export/):
  road.glb           render meshes, chunked every ~100 m for culling; materials named SV8_*
  road_collision.bin triangle soup of the surfaces a wheel or the body can touch (exact render surface)
  road_barriers.bin  the same for guardrails, walls and poles (a separate, low-friction Jolt body)
  road_report.json   counts and checks
Coordinates: Blender (X, Y, Z) = OpenGL (x, -z, y); glTF export converts back to Y-up.
"""
import bpy, bmesh, json, math, os, struct, sys
from mathutils import Vector, kdtree

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
EXP = os.path.join(ROOT, "world", "export")
args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []

C = json.load(open(os.path.join(EXP, "centerline.json")))
S = C["samples"]
HALF, SHOULDER, DITCH_W = C["half_width"], C["shoulder"], C["ditch_width"]
N = len(S)
L_ROAD = C["length"]


def B(p):          # OpenGL (x, y, z) -> Blender
    return Vector((p[0], -p[2], p[1]))


def left_gl(smp):  # left vector in OpenGL xz
    return (smp["t"][1], -smp["t"][0])


def surf_y(smp, lat):
    lc = max(-HALF, min(HALF, lat))
    return smp["p"][1] + smp["bank_left"] * lc - smp["crown"] * abs(lc)


def offset_point(smp, lat, dy=0.0, along=0.0):
    lx, lz = left_gl(smp)
    x = smp["p"][0] + lx * lat + smp["t"][0] * along
    z = smp["p"][2] + lz * lat + smp["t"][1] * along
    return Vector((x, -z, surf_y(smp, lat) + dy))


# ------------------------------------------------------------------------------ scene setup
def collection(name, parent=None):
    c = bpy.data.collections.get(name) or bpy.data.collections.new(name)
    par = parent or bpy.context.scene.collection
    if c.name not in [x.name for x in par.children]:
        par.children.link(c)
    return c


world_col = collection("SV8_World")
for o in list(world_col.all_objects):
    if o.name != "MRoadGenerator":   # the generator lives here after the first run: keep it
        bpy.data.objects.remove(o, do_unlink=True)
ext_col = collection("SV8_Extensions", world_col)


def material(name, rgb, rough=0.8, metal=0.0):
    m = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    m.diffuse_color = (*rgb, 1.0)
    m.roughness, m.metallic = rough, metal
    m.use_nodes = True
    bsdf = m.node_tree.nodes.get("Principled BSDF")
    if bsdf:
        bsdf.inputs["Base Color"].default_value = (*rgb, 1.0)
        bsdf.inputs["Roughness"].default_value = rough
        bsdf.inputs["Metallic"].default_value = metal
    return m


MAT = dict(
    asphalt=material("SV8_Asphalt", (0.09, 0.09, 0.095), 0.85),
    white=material("SV8_LineWhite", (0.8, 0.8, 0.78), 0.6),
    yellow=material("SV8_LineYellow", (0.85, 0.6, 0.12), 0.6),
    concrete=material("SV8_Concrete", (0.5, 0.49, 0.46), 0.9),
    wall=material("SV8_RetainingWall", (0.45, 0.44, 0.41), 0.9),
    rail=material("SV8_Guardrail", (0.7, 0.71, 0.72), 0.35, 1.0),
    post=material("SV8_GuardrailPost", (0.66, 0.67, 0.68), 0.4, 1.0),
    reflector=material("SV8_Reflector", (0.9, 0.5, 0.05), 0.3),
    pole=material("SV8_PoleConcrete", (0.47, 0.46, 0.43), 0.85),
    steel=material("SV8_PoleSteel", (0.42, 0.43, 0.44), 0.55, 1.0),
    insulator=material("SV8_Insulator", (0.75, 0.74, 0.70), 0.25),
    wire=material("SV8_Wire", (0.025, 0.025, 0.025), 0.45),
    sleeve_y=material("SV8_SleeveYellow", (0.85, 0.62, 0.03), 0.5),
    sleeve_k=material("SV8_SleeveBlack", (0.03, 0.03, 0.03), 0.5),
)


def mesh_object(name, bm, mat_list, col=ext_col):
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    for m in mat_list:
        me.materials.append(m)
    ob = bpy.data.objects.new(name, me)
    col.objects.link(ob)
    return ob


# ------------------------------------------------------------------------------ centreline object
def build_centerline():
    me = bpy.data.meshes.new("SV8_Centerline")
    me.vertices.add(N)
    me.vertices.foreach_set("co", [c for smp in S for c in B(smp["p"])])
    for name, t in (("bank_left", "FLOAT"), ("crown", "FLOAT"), ("s", "FLOAT"), ("left", "FLOAT_VECTOR")):
        me.attributes.new(name, t, "POINT")
    me.attributes["bank_left"].data.foreach_set("value", [smp["bank_left"] for smp in S])
    me.attributes["crown"].data.foreach_set("value", [smp["crown"] for smp in S])
    me.attributes["s"].data.foreach_set("value", [smp["s"] for smp in S])
    lv = []
    for smp in S:
        lx, lz = left_gl(smp)
        lv += [lx, -lz, 0.0]
    me.attributes["left"].data.foreach_set("vector", lv)
    ob = bpy.data.objects.new("SV8_Centerline", me)
    world_col.objects.link(ob)
    ob.hide_render = True
    return ob


# ------------------------------------------------------------------------------ MRoadGen
def gen_inputs(mod):
    return {it.name: it.identifier for it in mod.node_group.interface.items_tree
            if getattr(it, "in_out", "") == "INPUT" and it.item_type == "SOCKET"}


def setin(mod, ids, name, value):
    getattr(mod.properties.inputs, ids[name]).value = value


def superelevation_group(center_obj):
    """SV8_Superelevation: tilt MRoadGen's level cross-section by the design superelevation."""
    name = "SV8_Superelevation"
    g = bpy.data.node_groups.get(name)
    if g:
        bpy.data.node_groups.remove(g)
    g = bpy.data.node_groups.new(name, "GeometryNodeTree")
    g.interface.new_socket("Geometry", in_out="INPUT", socket_type="NodeSocketGeometry")
    g.interface.new_socket("Geometry", in_out="OUTPUT", socket_type="NodeSocketGeometry")
    hw = g.interface.new_socket("Half Width", in_out="INPUT", socket_type="NodeSocketFloat")
    hw.default_value = HALF
    nd, ln = g.nodes, g.links
    gin, gout = nd.new("NodeGroupInput"), nd.new("NodeGroupOutput")
    info = nd.new("GeometryNodeObjectInfo"); info.inputs["Object"].default_value = center_obj
    info.transform_space = "RELATIVE"
    pos = nd.new("GeometryNodeInputPosition")
    near = nd.new("GeometryNodeSampleNearest"); near.domain = "POINT"
    ln.new(info.outputs["Geometry"], near.inputs["Geometry"]); ln.new(pos.outputs["Position"], near.inputs["Sample Position"])

    def sample(attr, dtype):
        si = nd.new("GeometryNodeSampleIndex"); si.data_type = dtype; si.domain = "POINT"
        ln.new(info.outputs["Geometry"], si.inputs["Geometry"])
        if attr == "position":
            src = nd.new("GeometryNodeInputPosition"); out = src.outputs["Position"]
        else:
            src = nd.new("GeometryNodeInputNamedAttribute"); src.data_type = dtype
            src.inputs["Name"].default_value = attr; out = src.outputs["Attribute"]
        ln.new(out, si.inputs["Value"]); ln.new(near.outputs["Index"], si.inputs["Index"])
        return si.outputs["Value"]

    pc, left = sample("position", "FLOAT_VECTOR"), sample("left", "FLOAT_VECTOR")
    bank, crown = sample("bank_left", "FLOAT"), sample("crown", "FLOAT")
    sub = nd.new("ShaderNodeVectorMath"); sub.operation = "SUBTRACT"
    ln.new(pos.outputs["Position"], sub.inputs[0]); ln.new(pc, sub.inputs[1])
    dot = nd.new("ShaderNodeVectorMath"); dot.operation = "DOT_PRODUCT"
    ln.new(sub.outputs["Vector"], dot.inputs[0]); ln.new(left, dot.inputs[1])
    clamp = nd.new("ShaderNodeClamp")
    ln.new(dot.outputs["Value"], clamp.inputs["Value"])
    neg = nd.new("ShaderNodeMath"); neg.operation = "MULTIPLY"; neg.inputs[1].default_value = -1.0
    ln.new(gin.outputs["Half Width"], neg.inputs[0])
    ln.new(neg.outputs[0], clamp.inputs["Min"]); ln.new(gin.outputs["Half Width"], clamp.inputs["Max"])
    m1 = nd.new("ShaderNodeMath"); m1.operation = "MULTIPLY"
    ln.new(bank, m1.inputs[0]); ln.new(clamp.outputs[0], m1.inputs[1])
    ab = nd.new("ShaderNodeMath"); ab.operation = "ABSOLUTE"; ln.new(clamp.outputs[0], ab.inputs[0])
    m2 = nd.new("ShaderNodeMath"); m2.operation = "MULTIPLY"
    ln.new(crown, m2.inputs[0]); ln.new(ab.outputs[0], m2.inputs[1])
    dz = nd.new("ShaderNodeMath"); dz.operation = "SUBTRACT"
    ln.new(m1.outputs[0], dz.inputs[0]); ln.new(m2.outputs[0], dz.inputs[1])
    comb = nd.new("ShaderNodeCombineXYZ"); ln.new(dz.outputs[0], comb.inputs["Z"])
    setp = nd.new("GeometryNodeSetPosition")
    ln.new(gin.outputs["Geometry"], setp.inputs["Geometry"]); ln.new(comb.outputs["Vector"], setp.inputs["Offset"])
    ln.new(setp.outputs["Geometry"], gout.inputs["Geometry"])
    return g


def build_mroadgen(center_obj):
    gen = bpy.data.objects["MRoadGenerator"]
    for c in list(gen.users_collection):
        c.objects.unlink(gen)
    world_col.objects.link(gen)
    names = [vg.name for vg in gen.vertex_groups]
    step = 2
    idx = list(range(0, N, step))
    if idx[-1] != N - 1:
        idx.append(N - 1)
    bm = bmesh.new()
    vs = [bm.verts.new(B(S[i]["p"])) for i in idx]
    for a, b in zip(vs, vs[1:]):
        bm.edges.new((a, b))
    me = bpy.data.meshes.new("SV8_RoadCenterline_Gen")
    bm.to_mesh(me); bm.free()
    gen.data = me
    for n in names:
        if n not in gen.vertex_groups:
            gen.vertex_groups.new(name=n)
    solid = [k for k, i in enumerate(idx) if S[i]["no_pass"]]
    gen.vertex_groups["SolidCenterLine"].add(solid, 1.0, "REPLACE")
    gen.vertex_groups["DisableRaycast"].add(list(range(len(idx))), 1.0, "REPLACE")
    mod = gen.modifiers["MRoadGenerator"]
    ids = gen_inputs(mod)
    for k, v in (("Viewport", "Final (Slow)"), ("Render", "Final (Slow)"), ("Raycast", False), ("Offset", 0.0),
                 ("Road Width", 2 * HALF), ("Merge Distance", 0.5), ("SubdLevel", 3), ("Road B", False),
                 ("Outline Inset", 0.25), ("Dashed Outline Enable", False), ("Outlines Disable", False),
                 ("Centerline Thickness", 1.0), ("1st Centerline Length", 5.0), ("1st Centerline Gap", 5.0),
                 ("2nd Centerline Enable", False), ("Double Solid CenterLine", False), ("Solid Centerline Assign", True),
                 ("2nd Centerline Assign", False), ("GuardRails Assign", False), ("Curb Assign", False),
                 ("Sidewalk Assign", False), ("Embankment", False), ("Markings Disable", False),
                 ("Road", MAT["asphalt"]), ("Outlines", MAT["white"]), ("Dashed Centerlines", MAT["white"]),
                 ("Solid CenterLine", MAT["yellow"]), ("Concrete", MAT["concrete"]), ("Metal", MAT["rail"])):
        try:
            setin(mod, ids, k, v)
        except Exception as e:
            print("WARN input", k, e)
    sup = gen.modifiers.get("SV8_Superelevation") or gen.modifiers.new("SV8_Superelevation", "NODES")
    sup.node_group = superelevation_group(center_obj)
    return gen


# ------------------------------------------------------------------------------ extensions
def sweep(name, profile, rows, mat_list, closed=False, mat_index=0):
    """Sweep a 2D profile [(lat, dy), ...] along rows of samples (one ring per row). rows is a
    list of runs; each run is a list of (smp, lat0) where lat0 shifts the profile laterally."""
    bm = bmesh.new()
    uvl = bm.loops.layers.uv.new("UVMap")
    for run in rows:
        rings, along = [], 0.0
        prev = None
        for smp, side in run:
            ring = []
            for (lat, dy) in profile:
                ring.append(bm.verts.new(offset_point(smp, side * lat, dy)))
            if prev is not None:
                along += (Vector(smp["p"]) - Vector(prev["p"])).length
            prev = smp
            rings.append((ring, along))
        for (r0, a0), (r1, a1) in zip(rings, rings[1:]):
            for j in range(len(profile) - (0 if closed else 1)):
                j1 = (j + 1) % len(profile)
                f = bm.faces.new((r0[j], r1[j], r1[j1], r0[j1])) if side > 0 else bm.faces.new((r0[j1], r1[j1], r1[j], r0[j]))
                f.material_index = mat_index
                vlen = [0.0]
                for k in range(1, len(profile)):
                    vlen.append(vlen[-1] + math.hypot(profile[k][0] - profile[k - 1][0], profile[k][1] - profile[k - 1][1]))
                for loop in f.loops:
                    v = loop.vert
                    a = a1 if v in r1 else a0
                    jj = (r1 if v in r1 else r0).index(v)
                    loop[uvl].uv = (a, vlen[jj])
    bm.normal_update()
    return mesh_object(name, bm, mat_list)


def runs(flag):
    """Contiguous runs of samples where flag(i) is true -> [[i0..i1], ...]"""
    out, cur = [], []
    for i in range(N):
        if flag(i):
            cur.append(i)
        elif cur:
            out.append(cur); cur = []
    if cur:
        out.append(cur)
    return [r for r in out if len(r) > 3]


def build_ditches():
    e = HALF + SHOULDER
    # U-ditch: inner lip at the shoulder, 0.35 deep, 0.5 wide, 7 cm walls (seen from the road)
    prof = [(HALF - 0.12, -0.10), (HALF - 0.02, -0.012), (e - DITCH_W, -0.04 - 0.04 * SHOULDER + 0.02),
            (e - DITCH_W, -0.40), (e, -0.40), (e, -0.04 * SHOULDER + 0.02), (e + 0.07, -0.04 * SHOULDER + 0.02),
            (e + 0.52, -0.04 * SHOULDER + 0.09), (e + 0.56, -0.55)]      # Phase 9: concrete apron to the foot of the slope
    objs = []
    for si, sg in ((0, 1.0), (1, -1.0)):
        for r in runs(lambda i: S[i]["ditch"][si]):
            objs.append(sweep("SV8_Ditch_%s_%04d" % ("L" if si == 0 else "R", r[0]), prof, [[(S[i], sg) for i in r]], [MAT["concrete"]]))
    return objs


def build_walls():
    e = HALF + SHOULDER + 0.25
    objs = []
    for si, sg in ((0, 1.0), (1, -1.0)):
        for r in runs(lambda i: S[i]["wall"][si] > 0.05):
            bm_prof = None
            rows = []
            # per-sample height: build directly
            bm = bmesh.new(); uvl = bm.loops.layers.uv.new("UVMap")
            rings, along, prev = [], 0.0, None
            for i in r:
                smp = S[i]
                h = max(0.6, smp["wall"][si])
                base = -0.04 * SHOULDER - 0.5      # the footing goes below the shoulder
                # face, coping, and a 1.45 m deep top that covers the terrain's rise behind the face
                prof = [(e, base), (e, h - 0.15), (e - 0.03, h - 0.12), (e - 0.03, h), (e + 1.45, h), (e + 1.55, h - 1.0)]
                ring = [bm.verts.new(offset_point(smp, sg * lat, dy)) for lat, dy in prof]
                if prev is not None:
                    along += (Vector(smp["p"]) - Vector(prev["p"])).length
                prev = smp
                rings.append((ring, along, h))
            # Phase 9: the wall used to stop in the air, and its deep top looked like a tunnel's roof.
            # Each end now runs on for 5 m, sinking and turning into the slope, and is closed.
            for end in (0, -1):
                i0, step_i = (r[0], -1) if end == 0 else (r[-1], 1)
                for k in range(1, 6):
                    i = i0 + step_i * k
                    if not 0 <= i < N: break
                    smp, t = S[i], k / 5.0
                    h0 = max(0.6, S[i0]["wall"][si]); h = h0 * (1 - t) ** 1.2 - 0.25 * t; tl = 0.9 * t * t; base = -0.04 * SHOULDER - 0.9
                    prof = [(e + tl, base), (e + tl, h - 0.15), (e - 0.03 + tl, h - 0.12), (e - 0.03 + tl, h), (e + 1.45 * (1 - 0.6 * t) + tl, h), (e + 1.55 * (1 - 0.6 * t) + tl, h - 1.0)]
                    ring = [bm.verts.new(offset_point(smp, sg * lat, dy)) for lat, dy in prof]
                    if end == 0: rings.insert(0, (ring, rings[0][1] - 1.0, h))
                    else: rings.append((ring, rings[-1][1] + 1.0, h))
            for rg in (rings[0], rings[-1]):
                bm.faces.new(rg[0]); bm.faces.new([bm.verts.new(v.co) for v in rg[0][::-1]])
            for (r0, a0, h0), (r1, a1, h1) in zip(rings, rings[1:]):
                for j in range(5):
                    q = (r0[j], r1[j], r1[j + 1], r0[j + 1]) if sg > 0 else (r0[j + 1], r1[j + 1], r1[j], r0[j])      # Phase 9: was wound inside out (a see-through wall)
                    f = bm.faces.new(q)
                    for loop in f.loops:
                        v = loop.vert
                        a = a1 if v in r1 else a0
                        loop[uvl].uv = (a, v.co.z)
            bm.normal_update()
            objs.append(mesh_object("SV8_Wall_%s_%04d" % ("L" if si == 0 else "R", r[0]), bm, [MAT["wall"]]))
    return objs


def build_guardrails():
    """Japanese W-beam (MRoadGen's GuardrailProfile, 350 mm tall, centre ~0.6 m), round posts
    every 2 m, flared and buried end terminals."""
    prof_obj = bpy.data.objects.get("GuardrailProfile")
    prof = None
    if prof_obj and prof_obj.type == "CURVE" and prof_obj.data.splines:
        pts = [p.co for p in prof_obj.data.splines[0].points]
        ys = [p[1] for p in pts]; zs = [p[2] for p in pts]
        # normalise to a 0.35 m tall, ~0.08 m deep section
        y0, y1, z0, z1 = min(ys), max(ys), min(zs), max(zs)
        if (z1 - z0) > 1e-4:
            prof = [((p[1] - y0) / max(1e-4, (y1 - y0)) * 0.08, (p[2] - z0) / (z1 - z0) * 0.35) for p in pts]
    if not prof:
        prof = [(0.0, 0.0), (0.05, 0.06), (0.05, 0.12), (0.0, 0.175), (0.05, 0.23), (0.05, 0.29), (0.0, 0.35)]
    print("guardrail profile points", len(prof))
    rail_lat = HALF + 0.55
    objs = []
    from mathutils import Matrix
    # Phase 8.3: a guardrail never stands in the U-ditch (its posts used to rise out of the
    # channel where a run overlapped a ditch on the same side), and every run ends in the
    # Japanese rounded end piece: the beam turns 90 degrees away from the road on a 0.45 m
    # radius, with a post at its tip (before, the beams stopped bluntly in the grass)
    for si, sg in ((0, 1.0), (1, -1.0)):
        for r in runs(lambda i: S[i]["guard"][si] and not any(S[j]["ditch"][si] for j in range(max(0, i - 1), min(N, i + 2)))):
            run = [(S[i], sg) for i in r]
            beam = [(rail_lat - 0.08 + p[0], 0.43 + p[1] - 0.04 * (SHOULDER * 0.5)) for p in prof]
            ob = sweep("SV8_Guardrail_%s_%04d" % ("L" if si == 0 else "R", r[0]), beam, [run], [MAT["rail"]])
            # posts (114.3 mm round), every 2 m
            bm = bmesh.new()
            def post_at(c):
                bmesh.ops.create_cone(bm, cap_ends=True, segments=10, radius1=0.057, radius2=0.057, depth=1.4,
                                      matrix=Matrix.Translation(c + Vector((0, 0, 0.7 - 0.55))))
            for k, i in enumerate(r[::2]):
                post_at(offset_point(S[i], sg * (rail_lat + 0.06), -0.04 * SHOULDER * 0.6))
            # rounded end pieces at both ends of the run
            bme = bmesh.new()
            uvl = bme.loops.layers.uv.new("UVMap")
            R_END, STEPS = 0.45, 7
            for end, fdir in ((r[0], -1.0), (r[-1], 1.0)):
                smp = S[end]
                lx, lz = left_gl(smp)
                side = Vector((sg * lx, -sg * lz, 0.0))                      # away from the road (Blender xy)
                fwd = Vector((smp["t"][0], -smp["t"][1], 0.0)) * fdir        # beyond the run's end
                rail0 = offset_point(smp, sg * rail_lat, 0.0)
                centre = rail0 + side * R_END
                rings = []
                for k in range(STEPS + 1):
                    th = math.radians(90.0 * k / STEPS)
                    on_path = centre - side * R_END * math.cos(th) + fwd * R_END * math.sin(th)
                    n = side * math.cos(th) - fwd * math.sin(th)              # the profile's lateral axis
                    rings.append([bme.verts.new(on_path + n * (lat - rail_lat) + Vector((0, 0, dy))) for lat, dy in beam])
                for k in range(STEPS):
                    for j in range(len(beam) - 1):
                        q = (rings[k][j], rings[k + 1][j], rings[k + 1][j + 1], rings[k][j + 1])
                        if (sg > 0) == (fdir > 0):
                            q = q[::-1]
                        f = bme.faces.new(q)
                        for loop in f.loops:
                            loop[uvl].uv = (0.0, loop.vert.co.z)
                tip = centre + fwd * R_END
                post_at(Vector((tip.x, tip.y, offset_point(smp, sg * (rail_lat + 0.06), -0.04 * SHOULDER * 0.6).z)))
            bme.normal_update()
            bm.normal_update()
            objs.append(ob)
            objs.append(mesh_object(ob.name.replace("Guardrail", "GuardrailEnds"), bme, [MAT["rail"]]))
            objs.append(mesh_object(ob.name.replace("Guardrail", "GuardrailPosts"), bm, [MAT["post"]]))
    return objs


def build_junction():
    """Flat asphalt joining the loop road's outer edge (z = -49.5) to the road start (z = -55),
    with 5 m kerb-radius fillets either side (quarter circles)."""
    x0, zj, zs = C["junction"][0], C["junction"][1], S[0]["p"][2]
    y = 0.0
    R = 5.5
    bm = bmesh.new()
    pts = []
    # concave kerb-radius fillets: west arc centred at (x0-H-R, zj-R) from the loop edge
    # (x0-H-R, zj) down to the road edge (x0-H, zj-R); east arc mirrored (OpenGL x, z)
    for k in range(9):
        th = math.radians(90.0 * (1 - k / 8))
        pts.append((x0 - HALF - R + R * math.cos(th), zj - R + R * math.sin(th)))
    pts.append((x0 - HALF, zs))
    pts.append((x0 + HALF, zs))
    for k in range(9):
        th = math.radians(180.0 - 90.0 * k / 8)
        pts.append((x0 + HALF + R + R * math.cos(th), zj - R + R * math.sin(th)))
    vs = [bm.verts.new((px, -pz, y + 0.0)) for px, pz in pts]
    f = bm.faces.new(vs)
    f.normal_update()
    if f.normal.z < 0:
        f.normal_flip()
    bmesh.ops.triangulate(bm, faces=[f])
    uvl = bm.loops.layers.uv.new("UVMap")
    for f in bm.faces:
        for loop in f.loops:
            loop[uvl].uv = (loop.vert.co.x - x0, -(-loop.vert.co.y - zs))
    bm.normal_update()
    return mesh_object("SV8_Junction", bm, [MAT["asphalt"]])


END_CUT = [0.0]     # station offset (<= 0, from the road's end) where the road hands over to the plaza


def near_end(co, which=-1, r=20.0):
    """Within r metres (xz) of the road's start (which=0) or end (which=-1): the half-plane tests
    below must only apply there (the hairpins lie on the far side of those planes too)."""
    E = S[which]
    return math.hypot(co.x - E["p"][0], -co.y - E["p"][2]) < r


def end_offset(co):
    """Signed distance of a Blender point past the road's end along the final heading."""
    E = S[-1]
    return (co.x - E["p"][0]) * E["t"][0] + (-co.y - E["p"][2]) * E["t"][1]


def build_plaza():
    """The plaza continues the road from a straight cut 3 m before MRoadGen's rounded end cap."""
    bo = bpy.data.objects.get("SV8_RoadBaked")
    if bo:
        vals = sorted({round(end_offset(bo.matrix_world @ v.co), 3) for v in bo.data.vertices
                       if near_end(bo.matrix_world @ v.co) and -6.0 < end_offset(bo.matrix_world @ v.co) <= -3.0})
        END_CUT[0] = vals[-1] if vals else 0.0
    print("plaza starts at", END_CUT[0], "m from the road end")
    P = C["plaza"]
    cx, cz, ux, uz, y = P["cx"], P["cz"], P["ux"], P["uz"], P["y"]
    Lh, Wh, R = P["length"] / 2, P["half_width"], P["corner_radius"]
    pts = []
    for (sx, sz) in ((1, 1), (-1, 1), (-1, -1), (1, -1)):
        r = R if sx > 0 else 0.0          # square where the road comes in: no gap at its end
        ccx, ccz = (sx * (Lh - r) if sx > 0 else -Lh + END_CUT[0]), sz * (Wh - r)
        a0 = {(1, 1): 0, (-1, 1): 90, (-1, -1): 180, (1, -1): 270}[(sx, sz)]
        for k in (range(7) if r > 0 else range(1)):
            a = math.radians(a0 + 90 * k / 6)
            pts.append((ccx + r * math.cos(a), ccz + r * math.sin(a)))
    bm = bmesh.new()
    vs = []
    for a, b in pts:
        x = cx + ux * a - uz * b
        z = cz + uz * a + ux * b
        vs.append(bm.verts.new((x, -z, y)))
    face = bm.faces.new(vs)
    face.normal_update()
    if face.normal.z < 0:
        face.normal_flip()
    bmesh.ops.triangulate(bm, faces=[face])
    uvl = bm.loops.layers.uv.new("UVMap")
    for f in bm.faces:
        for loop in f.loops:
            loop[uvl].uv = (loop.vert.co.x, loop.vert.co.y)
    bm.normal_update()
    plaza = mesh_object("SV8_Plaza", bm, [MAT["asphalt"]])
    # parking bays on the hill side (2.5 m x 5 m, white lines 15 cm)
    bm = bmesh.new()
    for k in range(7):
        a = -Lh + 6.0 + k * 2.5
        hs = P.get("hill", -1)
        for (a0, a1, b0, b1) in ((a - 0.075, a + 0.075, hs * (Wh - 0.6), hs * (Wh - 5.6)),):
            q = []
            for (aa, bb) in ((a0, b0), (a1, b0), (a1, b1), (a0, b1)):
                x = cx + ux * aa - uz * bb
                z = cz + uz * aa + ux * bb
                q.append(bm.verts.new((x, -z, y + 0.012)))
            f = bm.faces.new(q)
            f.normal_update()
            if f.normal.z < 0:
                f.normal_flip()
    bm.normal_update()
    lines = mesh_object("SV8_PlazaLines", bm, [MAT["white"]])
    return [plaza, lines]


# ------------------------------------------------------------------------------ Phase 8.4 structures
_GROUND = []


def ground_gl(x, z):
    """Graded terrain height (terrain_near.f32) at an OpenGL (x, z); None outside the grid."""
    if not _GROUND:
        import numpy as np
        hdr = json.load(open(os.path.join(EXP, "terrain_near.f32.json")))
        _GROUND.append((hdr, np.fromfile(os.path.join(EXP, "terrain_near.f32"), np.float32).reshape(hdr["nz"], hdr["nx"])))
    hdr, H = _GROUND[0]
    fx, fz = (x - hdr["x0"]) / hdr["step"], (z - hdr["z0"]) / hdr["step"]
    i, j = int(math.floor(fx)), int(math.floor(fz))
    if not (0 <= i < hdr["nx"] - 1 and 0 <= j < hdr["nz"] - 1):
        return None
    tx, tz = fx - i, fz - j
    a = H[j, i] * (1 - tx) + H[j, i + 1] * tx
    b = H[j + 1, i] * (1 - tx) + H[j + 1, i + 1] * tx
    return float(a * (1 - tz) + b * tz)


def box_uv(bm, scale=1.0):
    """World-space box projection (metres): the concrete and steel textures need no seams planned."""
    uvl = bm.loops.layers.uv.get("UVMap") or bm.loops.layers.uv.new("UVMap")
    for f in bm.faces:
        n = f.normal
        ax = max(range(3), key=lambda k: abs(n[k]))
        for loop in f.loops:
            c = loop.vert.co
            loop[uvl].uv = ((c.y, c.z) if ax == 0 else (c.x, c.z) if ax == 1 else (c.x, c.y))
            loop[uvl].uv = (loop[uvl].uv[0] * scale, loop[uvl].uv[1] * scale)


def solid(name, mat, build):
    """A closed solid from build(bm) -> list of ring lists (each a list of prisms' rings):
    quads between consecutive rings, both ends capped, normals made consistent outward."""
    bm = bmesh.new()
    for rings in build(bm):
        for r0, r1 in zip(rings, rings[1:]):
            n = len(r0)
            for j in range(n):
                bm.faces.new((r0[j], r0[(j + 1) % n], r1[(j + 1) % n], r1[j]))
        bm.faces.new(rings[0])
        bm.faces.new(rings[-1][::-1])
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    bm.normal_update()
    box_uv(bm)
    return mesh_object(name, bm, [mat])


def frame_pt(smp, a, b, y):
    """Blender point at `a` metres along the road and `b` to its left of sample smp, height y."""
    lx, lz = left_gl(smp)
    x = smp["p"][0] + smp["t"][0] * a + lx * b
    z = smp["p"][2] + smp["t"][1] * a + lz * b
    return Vector((x, -z, y))


def build_bridge():
    """The bridge over the stream gully: a concrete deck with curbs and parapets carrying a
    galvanised top rail, twin girders, wall-type piers with caps on spans <= 24 m, and an
    abutment at each end (the road's asphalt runs on over the deck)."""
    objs = []
    L = HALF + 0.65
    for r in runs(lambda i: S[i].get("bridge", False)):
        idx = list(range(max(0, r[0] - 2), min(N, r[-1] + 3)))
        deck = [(L, -0.95), (L, 0.18), (HALF + 0.02, 0.18), (HALF + 0.02, -0.03), (-(HALF + 0.02), -0.03),
                (-(HALF + 0.02), 0.18), (-L, 0.18), (-L, -0.95)]
        girders = [[(gc + 0.6, -0.9), (gc - 0.6, -0.9), (gc - 0.45, -2.0), (gc + 0.45, -2.0)] for gc in (-1.9, 1.9)]
        def rings_of(prof):
            return lambda bm: [[[bm.verts.new(offset_point(S[i], lat, dy)) for lat, dy in prof] for i in idx]]
        tag = "%04d" % r[0]
        objs.append(solid("SV8_BridgeDeck_" + tag, MAT["concrete"], rings_of(deck)))
        for k, g in enumerate(girders):
            objs.append(solid("SV8_BridgeGirder%d_%s" % (k, tag), MAT["concrete"], rings_of(g)))
        for sg in (1.0, -1.0):
            par = [(sg * (HALF + 0.35), 0.12), (sg * (HALF + 0.35), 0.85), (sg * (L + 0.02), 0.85), (sg * (L + 0.02), 0.12)]
            objs.append(solid("SV8_BridgeParapet%s_%s" % ("L" if sg > 0 else "R", tag), MAT["wall"], rings_of(par)))
            tube = [(sg * (HALF + 0.45) + 0.04 * math.cos(a), 1.12 + 0.04 * math.sin(a)) for a in [k * math.pi / 4 for k in range(8)]]
            objs.append(solid("SV8_BridgeRail%s_%s" % ("L" if sg > 0 else "R", tag), MAT["rail"], rings_of(tube)))
            def posts(bm, sg=sg):
                out = []
                for i in idx[1:-1:2]:
                    out.append([[bm.verts.new(offset_point(S[i], sg * (HALF + 0.45) + dl, dy, da)) for da, dl in
                                 ((-0.04, -0.04), (0.04, -0.04), (0.04, 0.04), (-0.04, 0.04))] for dy in (0.8, 1.1)])
                return out
            objs.append(solid("SV8_BridgeRailPosts%s_%s" % ("L" if sg > 0 else "R", tag), MAT["post"], posts))
        # piers (spans <= 24 m) and abutments
        n_sp = max(1, math.ceil(len(r) / 24.0))
        piers = [r[0] + round(len(r) * k / n_sp) for k in range(1, n_sp)]
        def pier_block(bm, i, a0, a1, b0, b1, y_top, y_bot, round_ends=False):
            smp = S[i]
            pts = []
            if round_ends:      # oval-ended wall pier: semicircles across the flow
                rr = (a1 - a0) / 2
                for k in range(9):
                    th = math.pi / 2 + math.pi * k / 8
                    pts.append(((a0 + a1) / 2 + rr * math.cos(th + math.pi / 2) * -1, b0 + rr + rr * math.sin(th)))
                for k in range(9):
                    th = -math.pi / 2 + math.pi * k / 8
                    pts.append(((a0 + a1) / 2 + rr * math.cos(th + math.pi / 2) * -1, b1 - rr + rr * math.sin(th)))
            else:
                pts = [(a0, b0), (a1, b0), (a1, b1), (a0, b1)]
            return [[bm.verts.new(frame_pt(smp, a, b, y)) for a, b in pts] for y in (y_bot, y_top)]
        def ground_min(i, a0, a1, b0, b1):
            hs = [ground_gl(*((lambda v: (v.x, -v.y))(frame_pt(S[i], a, b, 0.0)))) for a in (a0, a1) for b in (b0, b1)]
            hs = [h for h in hs if h is not None]
            return min(hs) if hs else S[i]["p"][1] - 12.0
        def piers_build(bm):
            out = []
            for i in piers:
                y_soffit = S[i]["p"][1] - 2.0
                gnd = ground_min(i, -0.8, 0.8, -2.4, 2.4)
                out.append(pier_block(bm, i, -0.9, 0.9, -3.4, 3.4, y_soffit, y_soffit - 1.1))           # cap under the girders
                out.append(pier_block(bm, i, -0.7, 0.7, -2.4, 2.4, y_soffit - 1.0, gnd - 1.5, True))  # the wall pier
            return out
        if piers:
            objs.append(solid("SV8_BridgePiers_" + tag, MAT["concrete"], piers_build))
        def abutments(bm):
            out = []
            for i, a0, a1 in ((r[0], -1.6, 0.7), (r[-1], -0.7, 1.6)):
                gnd = ground_min(i, a0, a1, -(L + 0.6), L + 0.6)
                out.append(pier_block(bm, i, a0, a1, -(L + 0.6), L + 0.6, S[i]["p"][1] - 0.97, gnd - 2.0))
            return out
        objs.append(solid("SV8_BridgeAbutments_" + tag, MAT["concrete"], abutments))
        print("bridge: s %d-%d (%d m), %d piers" % (r[0], r[-1], len(r), len(piers)))
    return objs


def build_shed():
    """Rock shed (rockfall gallery) over the deepest cut of the upper legs: the roof slab rests
    on the retaining wall uphill and on a valley-side edge beam carried by columns every 4 m
    on a continuous footing curb (the car slides along the curb, as along a guardrail)."""
    objs = []
    sgn = 1.0 if C.get("shed_side", 1) == 0 else -1.0
    e = HALF + SHOULDER + 0.25
    for r in runs(lambda i: S[i].get("shed", False)):
        idx = list(range(r[0], r[-1] + 1))
        roof = [(e + 1.5, 5.85), (e + 1.5, 6.75), (-5.1, 6.55), (-5.1, 4.95), (-3.95, 4.95), (-3.95, 5.55), (e, 5.65)]
        curb = [(-3.95, -0.05), (-3.95, 0.45), (-5.15, 0.45), (-5.15, -0.8)]
        def rings_of(prof):
            return lambda bm: [[[bm.verts.new(offset_point(S[i], sgn * lat, dy)) for lat, dy in prof] for i in idx[::2] + ([idx[-1]] if len(idx) % 2 == 0 else [])]]
        tag = "%04d" % r[0]
        objs.append(solid("SV8_ShedRoof_" + tag, MAT["concrete"], rings_of(roof)))
        objs.append(solid("SV8_ShedCurb_" + tag, MAT["wall"], rings_of(curb)))
        def columns(bm):
            out = []
            for i in idx[1::4]:
                smp = S[i]
                yb = surf_y(smp, -sgn * HALF)
                ring = lambda y: [bm.verts.new(frame_pt(smp, a, sgn * b, y)) for a, b in ((-0.35, -4.1), (0.35, -4.1), (0.35, -5.0), (-0.35, -5.0))]
                out.append([ring(yb + 0.4), ring(yb + 5.0)])
            return out
        objs.append(solid("SV8_ShedColumns_" + tag, MAT["wall"], columns))
        print("rock shed: s %d-%d, %d columns, uphill %s" % (r[0], r[-1], len(idx[1::4]), "L" if sgn > 0 else "R"))
    return objs


def rail_polyline(name, pts, outward):
    """Guardrail along a polyline of OpenGL (x, y_ground, z) points: W-beam (as build_guardrails)
    facing the side opposite `outward` (unit OpenGL xz per point, away from the paved area),
    posts every ~2 m."""
    from mathutils import Matrix
    prof = [(0.0, 0.0), (0.05, 0.06), (0.05, 0.12), (0.0, 0.175), (0.05, 0.23), (0.05, 0.29), (0.0, 0.35)]
    bm = bmesh.new()
    rings = []
    for (x, y, z), (ox, oz) in zip(pts, outward):
        rings.append([bm.verts.new(Vector((x + ox * p[0], -(z + oz * p[0]), y + 0.43 + p[1]))) for p in prof])
    for r0, r1 in zip(rings, rings[1:]):
        for j in range(len(prof) - 1):
            bm.faces.new((r0[j], r1[j], r1[j + 1], r0[j + 1]))
    bm.normal_update()
    box_uv(bm)
    objs = [mesh_object(name, bm, [MAT["rail"]])]
    bp = bmesh.new()
    acc = 0.0
    for k, ((x, y, z), (ox, oz)) in enumerate(zip(pts, outward)):
        if k > 0:
            acc += math.hypot(x - pts[k - 1][0], z - pts[k - 1][2])
        if k == 0 or acc >= 2.0 or k == len(pts) - 1:
            acc = 0.0
            c = Vector((x + ox * 0.12, -(z + oz * 0.12), y + 0.7 - 0.55))
            bmesh.ops.create_cone(bp, cap_ends=True, segments=10, radius1=0.057, radius2=0.057, depth=1.4, matrix=Matrix.Translation(c))
    bp.normal_update()
    objs.append(mesh_object(name.replace("Guardrail", "GuardrailPosts"), bp, [MAT["post"]]))
    return objs


def rounded_outline(hl, hw, R, steps=7):
    """Rounded rectangle outline (a, b), counter-clockwise from the +a +b corner."""
    pts = []
    for (sa, sb), a0 in (((1, 1), 0), ((-1, 1), 90), ((-1, -1), 180), ((1, -1), 270)):
        ca, cb = sa * (hl - R), sb * (hw - R)
        for k in range(steps):
            th = math.radians(a0 + 90 * k / (steps - 1))
            pts.append((ca + R * math.cos(th), cb + R * math.sin(th)))
    return pts


def build_layby():
    """The scenic lay-by where the first section used to end: an asphalt pad beside the road
    on the valley side (its inner edge tucked under the road's), parking bays, and a guardrail
    along its outer edge."""
    import numpy as np
    pad = C.get("layby")
    if not pad:
        return []
    cx, cz, ux, uz = pad["cx"], pad["cz"], pad["ux"], pad["uz"]
    hl, hw, R, side = pad["half_length"], pad["half_width"], pad["radius"], pad["side"]
    es, ey = np.array(pad["edge_s"]), np.array(pad["edge_y"])
    yat = lambda a: float(np.interp(pad["s"] + a, es, ey)) - 0.012
    gl = lambda a, b: (cx + ux * a - uz * b, cz + uz * a + ux * b)
    bm = bmesh.new()
    vs = [bm.verts.new(Vector((gl(a, b)[0], -gl(a, b)[1], 0.0))) for a, b in rounded_outline(hl, hw, R)]
    f = bm.faces.new(vs)
    bmesh.ops.triangulate(bm, faces=[f])
    for _ in range(6):
        long_e = [e for e in bm.edges if e.calc_length() > 1.6]
        if not long_e:
            break
        bmesh.ops.subdivide_edges(bm, edges=long_e, cuts=1, use_grid_fill=False)
        bmesh.ops.triangulate(bm, faces=bm.faces[:])
    for v in bm.verts:
        a = (v.co.x - cx) * ux + (-v.co.y - cz) * uz
        v.co.z = yat(a)
    for f in bm.faces:
        f.normal_update()
        if f.normal.z < 0:
            f.normal_flip()
    uvl = bm.loops.layers.uv.new("UVMap")
    for f in bm.faces:
        for loop in f.loops:
            loop[uvl].uv = (loop.vert.co.x, loop.vert.co.y)
    bm.normal_update()
    objs = [mesh_object("SV8_Layby", bm, [MAT["asphalt"]])]
    # bays: 2.5 m wide, 5 m deep from the outer edge (b = -side * hw is the outer edge)
    bl = bmesh.new()
    ob_ = -side
    for k in range(int((2 * hl - 10.0) / 2.5) + 1):
        a = -hl + 5.0 + k * 2.5
        q = []
        for aa, bb in ((a - 0.075, hw - 0.5), (a + 0.075, hw - 0.5), (a + 0.075, hw - 5.5), (a - 0.075, hw - 5.5)):
            x, z = gl(aa, ob_ * bb)
            q.append(bl.verts.new(Vector((x, -z, yat(aa) + 0.012))))
        f = bl.faces.new(q)
        f.normal_update()
        if f.normal.z < 0:
            f.normal_flip()
    bl.normal_update()
    objs.append(mesh_object("SV8_LaybyLines", bl, [MAT["white"]]))
    # guardrail 0.45 m inside the outer outline: the outer long side and its two corners
    Ri = R - 0.45
    pts, outw = [], []
    arc = lambda ca, a0, a1: [(ca[0] + Ri * math.cos(math.radians(a0 + (a1 - a0) * k / 10)), ca[1] + Ri * math.sin(math.radians(a0 + (a1 - a0) * k / 10)), math.radians(a0 + (a1 - a0) * k / 10)) for k in range(11)]
    cb = ob_ * (hw - R)
    if ob_ > 0:   # outer edge at +b: corners at (-, +) from 180 -> 90 and (+, +) from 90 -> 0
        path = arc((-(hl - R), cb), 180, 90) + arc((hl - R, cb), 90, 0)
    else:         # outer edge at -b
        path = arc((-(hl - R), cb), 180, 270) + arc((hl - R, cb), 270, 360)
    for a, b, th in path:
        x, z = gl(a, b)
        ox, oz = gl(a + math.cos(th), b + math.sin(th))
        n = (ox - x, oz - z)
        pts.append((x, yat(a), z)); outw.append(n)
    objs += rail_polyline("SV8_Guardrail_Layby", pts, outw)
    return objs


def build_summit():
    """Summit turnaround (the plaza at the route's end): a retaining wall along the hill side,
    where the graded terrain steps up 3 m, and a guardrail round the valley side and the far end."""
    P = C["plaza"]
    cx, cz, ux, uz, y = P["cx"], P["cz"], P["ux"], P["uz"], P["y"]
    Lh, Wh, R, hill = P["length"] / 2, P["half_width"], P["corner_radius"], P.get("hill", -1)
    gl = lambda a, b: (cx + ux * a - uz * b, cz + uz * a + ux * b)
    objs = []
    a_in = -Lh + END_CUT[0] + 1.5            # where the road comes in (the square end)
    # hill side: wall face 0.95 m outside the paved edge (the terrain steps at SHOULDER + 0.25)
    off = SHOULDER + 0.2
    def wall_build(bm):
        rings = []
        segs = [(a, hill * (Wh + off), 0.0) for a in [a_in + k for k in range(int((Lh - R) - a_in) + 1)]]
        for k in range(1, 9):
            th = math.radians(90.0 * k / 8)
            segs.append(((Lh - R) + (R + off) * math.sin(th), hill * ((Wh - R) + (R + off) * math.cos(th)), th))
        for a, b, th in segs:
            n = (math.sin(th), hill * math.cos(th))           # outward (a, b)
            ring = []
            for d, dy in ((0.0, -0.5), (0.0, 3.35), (1.45, 3.35), (1.55, 2.3)):
                x, z = gl(a + n[0] * d, b + n[1] * d)
                ring.append(bm.verts.new(Vector((x, -z, y + dy))))
            rings.append(ring)
        return [rings]
    objs.append(solid("SV8_Wall_Summit", MAT["wall"], wall_build))
    # valley side and the far end
    pts, outw = [], []
    off_r = 0.55
    for a in [a_in + k * 1.0 for k in range(int((Lh - R) - a_in) + 1)]:
        x, z = gl(a, -hill * (Wh + off_r))
        pts.append((x, y, z)); outw.append((-(-uz) * hill, -ux * hill))
    def add(a, b, na, nb):
        x, z = gl(a, b)
        pts.append((x, y, z)); outw.append((ux * na - uz * nb, uz * na + ux * nb))
    for k in range(1, 9):                                  # the valley-side corner
        th = math.radians(90.0 * k / 8)
        add((Lh - R) + (R + off_r) * math.sin(th), -hill * ((Wh - R) + (R + off_r) * math.cos(th)), math.sin(th), -hill * math.cos(th))
    nfar = int(2 * (Wh - R) - 2.0)
    for k in range(1, nfar + 1):                           # across the far end, up to the wall's corner
        add(Lh + off_r, -hill * (Wh - R) + hill * k, 1.0, 0.0)
    objs += rail_polyline("SV8_Guardrail_Summit", pts, outw)
    return objs


# ------------------------------------------------------------------------------ bake + export
def bake_road(gen):
    """Evaluate MRoadGen + superelevation into a plain mesh; road-space UVs (u = lateral m,
    v = station m) on every face, lines lifted 8 mm against z-fighting."""
    dg = bpy.context.evaluated_depsgraph_get()
    ev = gen.evaluated_get(dg)
    me = bpy.data.meshes.new_from_object(ev, depsgraph=dg)
    ob = bpy.data.objects.new("SV8_RoadBaked", me)
    world_col.objects.link(ob)
    kd = kdtree.KDTree(N)
    for i, smp in enumerate(S):
        kd.insert(Vector((smp["p"][0], -smp["p"][2], 0.0)), i)
    kd.balance()
    bm = bmesh.new(); bm.from_mesh(me)
    uvl = bm.loops.layers.uv.get("UVMap") or bm.loops.layers.uv.new("UVMap")
    mats = [m.name if m else "" for m in me.materials]
    lines = {i for i, n in enumerate(mats) if n.startswith("SV8_Line")}
    line_vert = set()
    for f in bm.faces:
        if f.material_index in lines:
            line_vert.update(v.index for v in f.verts)
    before, after, vs_st = [], [], {}
    for v in bm.verts:
        st, lat, y = design_at(v.co.x, -v.co.y, kd)
        if abs(lat) < HALF - 0.1:
            before.append(v.co.z - y)
        if abs(lat) <= HALF + 0.05:          # conform to the design surface (exact match with the carved terrain)
            v.co.z = y + (0.008 if v.index in line_vert else 0.0)
        vs_st[v.index] = (lat, st)
    for f in bm.faces:
        for loop in f.loops:
            loop[uvl].uv = vs_st[loop.vert.index]
    bm.to_mesh(me); bm.free()
    before.sort()
    report["mroadgen_vs_design_mm"] = [round(before[0] * 1000, 1), round(before[len(before) // 2] * 1000, 1), round(before[-1] * 1000, 1)]
    print("MRoadGen surface vs design before conform (min / median / max mm):", report["mroadgen_vs_design_mm"])
    gen.hide_set(True); gen.hide_render = True
    return ob


def design_at(xg, zg, kd):
    """Design surface at an OpenGL (x, z): station, lateral offset and height, interpolated
    between the two nearest 1 m samples."""
    _, i, _ = kd.find(Vector((xg, -zg, 0.0)))
    a = S[i]
    al = (xg - a["p"][0]) * a["t"][0] + (zg - a["p"][2]) * a["t"][1]
    j = min(N - 1, i + 1) if al >= 0 else max(0, i - 1)
    b = S[j]
    seg = max(1e-6, math.hypot(b["p"][0] - a["p"][0], b["p"][2] - a["p"][2]))
    f = 0.0 if j == i else max(0.0, min(1.0, abs(al) / seg))
    lerp = lambda u, w: u + (w - u) * f
    px, pz = lerp(a["p"][0], b["p"][0]), lerp(a["p"][2], b["p"][2])
    tx, tz = lerp(a["t"][0], b["t"][0]), lerp(a["t"][1], b["t"][1])
    tl = math.hypot(tx, tz); tx, tz = tx / tl, tz / tl
    lx, lz = tz, -tx
    lat = (xg - px) * lx + (zg - pz) * lz
    along = (xg - px) * tx + (zg - pz) * tz
    lc = max(-HALF, min(HALF, lat))
    y = lerp(a["p"][1], b["p"][1]) + lerp(a["bank_left"], b["bank_left"]) * lc - lerp(a["crown"], b["crown"]) * abs(lc)
    return lerp(a["s"], b["s"]) + along, lat, y


def station_of(co, kd):
    _, i, _ = kd.find(Vector((co.x, co.y, 0.0)))
    return S[i]["s"]


def build_utility_poles():
    """Japanese roadside distribution line: tapered concrete poles (12 m, every ~32 m) on the
    left (uphill) verge, steel crossarm with three insulators carrying the power conductors,
    two black telecom cables lower down, a pole transformer every fifth pole and the
    yellow/black guard sleeve where a pole stands close to the edge. Conductors hang in
    catenaries between poles."""
    import numpy as np
    from mathutils import Matrix
    hdr = json.load(open(os.path.join(EXP, "terrain_near.f32.json")))
    H = np.fromfile(os.path.join(EXP, "terrain_near.f32"), np.float32).reshape(hdr["nz"], hdr["nx"])
    def ground(x, z):
        fx, fz = (x - hdr["x0"]) / hdr["step"], (z - hdr["z0"]) / hdr["step"]
        i, j = int(fx), int(fz)
        if not (0 <= i < hdr["nx"] - 1 and 0 <= j < hdr["nz"] - 1):
            return None
        tx, tz = fx - i, fz - j
        a = H[j, i] * (1 - tx) + H[j, i + 1] * tx
        b = H[j + 1, i] * (1 - tx) + H[j + 1, i + 1] * tx
        return float(a * (1 - tz) + b * tz)
    # Phase 8.3: where a pole may stand. Before, every pole went 1.1 m past the shoulder,
    # wherever that was: one rose out of the top of the retaining wall (its base hanging in the
    # air), and on the cut slopes they were seated at a single sample, so the downhill side of
    # the base floated and the uphill side was buried. Now a pole stands on the verge just
    # behind whatever edges the road there (the U-ditch's outer lip, the guardrail, or the
    # shoulder), never on or behind a retaining wall, on ground that is reasonably level
    # across its footing; the base is set at the lowest point of the footing, buried 0.5 m,
    # and a concrete footing collar covers it up to the highest point on sloping ground.
    # The line keeps to the left (uphill) verge; where that verge has no such site (the walled
    # cutting) it crosses to the other side of the road and back, as real distribution lines do.
    def lateral(i, side):
        s = S[i]
        if s["guard"][side]:
            return HALF + 0.55 + 0.06 + 0.75          # behind the guardrail posts
        if s["ditch"][side]:
            return HALF + SHOULDER + 0.07 + 0.42      # behind the ditch's outer lip
        return HALF + SHOULDER + 0.45
    def footing(x, z, r=0.34):
        hs = [ground(x + r * math.cos(a), z + r * math.sin(a)) for a in [k * math.pi / 4 for k in range(8)]] + [ground(x, z)]
        return None if any(h is None for h in hs) else (min(hs), max(hs))
    def site(i, side, tol=0.45):
        if i < 20 or i > N - 15:
            return None
        if any(S[j]["wall"][side] > 0.05 for j in range(max(0, i - 6), min(N, i + 7))):
            return None
        if any(S[j].get("bridge") or S[j].get("shed") for j in range(max(0, i - 12), min(N, i + 13))):
            return None                               # Phase 8.4: not on the bridge, not in the rock shed
        lb = C.get("layby")
        if lb and abs(S[i]["s"] - lb["s"]) < lb["half_length"] + 6.0:
            return None                               # nor in the lay-by
        smp = S[i]
        sg = 1.0 if side == 0 else -1.0
        lx, lz = left_gl(smp)
        lat = lateral(i, side)
        x, z = smp["p"][0] + sg * lx * lat, smp["p"][2] + sg * lz * lat
        fp = footing(x, z)
        if fp is None:
            return None
        lo, hi = fp
        rel = lo - smp["p"][1]
        if not (-3.0 < rel < 1.2) or hi - lo > tol:
            return None
        return (x, z, lo, hi, hi - lo)
    poles = []          # (base Vector (Blender), across Vector (unit, Blender xy, away from the road), height, station, footing top)
    i = 30
    skipped = 0
    side = 0
    while i < N - 15:
        best = None
        # stay on this side if at all possible; on steeper ground accept a taller footing
        # rather than stretching the span (long spans sagged to under 3 m above the slope)
        for tol in (0.45, 0.9):
            for sd in (side, 1 - side):
                for d in (0, 1, -1, 2, -2, 3, -3, 4, -4, 5, -5, 6, -6, 7, -7, 8, -8):   # nearest acceptable site, flattest first
                    st = site(i + d, sd, tol)
                    if st and (best is None or st[4] < best[2][4] - 0.08):
                        best = (i + d, sd, st)
                    if best and abs(d) >= 3:
                        break
                if best:
                    break
            if best:
                break
        if best is None:
            skipped += 1
            i += 4
            continue
        j, side, (x, z, lo, hi, _) = best
        lx, lz = left_gl(S[j])
        sg = 1.0 if side == 0 else -1.0
        poles.append((Vector((x, -z, lo - 0.5)), Vector((sg * lx, -sg * lz, 0.0)).normalized(), 12.0 + 0.5, j, hi))
        i = j + 32
    # where a span crosses rising ground (a chord over the inside of a bend), the lowest cable
    # comes too close to the slope: add a pole near the middle of that span
    def clearance(pa, pb):
        ga, gb = pa[0].z + 0.5, pb[0].z + 0.5
        worst = 99.0
        for k in range(41):
            u = k / 40.0
            x, y = pa[0].x + (pb[0].x - pa[0].x) * u, pa[0].y + (pb[0].y - pa[0].y) * u
            gz = ground(x, -y)
            if gz is not None:
                worst = min(worst, ga + 6.2 + (gb - ga) * u - 4.0 * 0.55 * u * (1.0 - u) - gz)
        return worst
    added = 0
    k = 0
    while k < len(poles) - 1:
        pa, pb = poles[k], poles[k + 1]
        if clearance(pa, pb) < 4.5 and pb[3] - pa[3] > 16:
            mid = (pa[3] + pb[3]) // 2
            best = None
            lxa, lza = left_gl(S[pa[3]])
            side_a = 0 if pa[1].x * lxa - pa[1].y * lza > 0.0 else 1     # keep to the side the span starts on
            for sd, tol in ((side_a, 0.45), (side_a, 0.9), (side_a, 1.2), (1 - side_a, 0.45), (1 - side_a, 0.9)):
                for d in (0, 1, -1, 2, -2, 3, -3, 4, -4, 5, -5, 6, -6, 7, -7):
                    st = site(mid + d, sd, tol)
                    if st:
                        best = (mid + d, sd, st)
                        break
                if best:
                    break
            if best:
                j, sd, (x, z, lo, hi, _) = best
                lx, lz = left_gl(S[j])
                sg = 1.0 if sd == 0 else -1.0
                poles.insert(k + 1, (Vector((x, -z, lo - 0.5)), Vector((sg * lx, -sg * lz, 0.0)).normalized(), 12.5, j, hi))
                added += 1
                continue
        k += 1
    print("utility poles added for cable clearance:", added)
    print("utility pole sites: %d placed, %d candidate stations rejected (wall, slope or range)" % (len(poles), skipped))
    report["utility_poles"] = [[round(p[0].x, 2), round(-p[0].y, 2), p[3]] for p in poles]
    bm_pole = bmesh.new(); bm_steel = bmesh.new(); bm_ins = bmesh.new(); bm_y = bmesh.new(); bm_k = bmesh.new()
    def cyl(bm, a, b, r0, r1, seg=10):
        d = b - a
        L = d.length
        q = d.normalized().to_track_quat("Z", "Y")
        M = Matrix.Translation((a + b) * 0.5) @ q.to_matrix().to_4x4()
        bmesh.ops.create_cone(bm, cap_ends=True, segments=seg, radius1=r0, radius2=r1, depth=L, matrix=M)
    def box(bm, c, ax, ay, az, sx, sy, sz):
        M = Matrix(((ax.x * sx, ay.x * sy, az.x * sz, c.x), (ax.y * sx, ay.y * sy, az.y * sz, c.y),
                    (ax.z * sx, ay.z * sy, az.z * sz, c.z), (0, 0, 0, 1)))
        bmesh.ops.create_cube(bm, size=1.0, matrix=M)
    up = Vector((0, 0, 1))
    attach = []         # per pole: conductor attachment points (power x3, telecom x2)
    bm_foot = bmesh.new()
    for k, (base, across, h, si, foot_top) in enumerate(poles):
        top = base + up * h
        g0 = base.z + 0.5                      # the lowest ground point under the footing
        cyl(bm_pole, base, top, 0.19, 0.12, 12)
        # concrete footing collar: from below the lowest to just above the highest ground point
        cyl(bm_foot, Vector((base.x, base.y, g0 - 0.25)), Vector((base.x, base.y, foot_top + 0.08)), 0.31, 0.29, 14)
        t = Vector((S[si]["t"][0], -S[si]["t"][1], 0.0)).normalized()
        arm = top - up * 0.55
        box(bm_steel, arm, across, t, up, 1.9, 0.09, 0.09)
        pts = []
        for o in (-0.85, 0.0, 0.85):
            p = arm + across * o
            cyl(bm_ins, p + up * 0.04, p + up * 0.2, 0.05, 0.035, 8)
            pts.append(p + up * 0.22)
        for hh in (7.0, 6.2):                  # telecom cables, above the ground at the pole
            c = Vector((base.x, base.y, g0)) + up * hh - across * 0.2
            box(bm_steel, c, across, t, up, 0.36, 0.05, 0.05)
            pts.append(c - across * 0.16)
        attach.append(pts)
        if k % 5 == 2:     # pole transformer
            c = base + up * (h - 2.4) - across * 0.42
            cyl(bm_steel, c - up * 0.55, c + up * 0.55, 0.26, 0.26, 14)
        if g0 > S[si]["p"][1] - 1.5:   # the striped sleeve, seen in the headlights (above the footing)
            for b in range(4):
                z0 = foot_top + 0.12 + 0.45 * b
                cyl(bm_y if b % 2 == 0 else bm_k, Vector((base.x, base.y, z0)), Vector((base.x, base.y, z0 + 0.45)), 0.205, 0.2, 12)
    bm_w = bmesh.new()
    def wire(a, b, sag, r):
        n = 14
        prev = None
        for j in range(n + 1):
            u = j / n
            p = a.lerp(b, u) - up * (4.0 * sag * u * (1.0 - u))
            if prev is not None:
                cyl(bm_w, prev, p, r, r, 4)
            prev = p
    spans = 0
    for k in range(len(poles) - 1):
        if (poles[k + 1][0] - poles[k][0]).length > 50.0:
            continue
        for w in range(5):
            power = w < 3
            wire(attach[k][w], attach[k + 1][w], 0.32 if power else 0.55, 0.011 if power else 0.028)
        spans += 1
    objs = []
    for bm, m, nm in ((bm_pole, "pole", "SV8_Poles"), (bm_steel, "steel", "SV8_PoleSteel"), (bm_ins, "insulator", "SV8_PoleInsulators"),
                      (bm_y, "sleeve_y", "SV8_PoleSleeveY"), (bm_k, "sleeve_k", "SV8_PoleSleeveK"), (bm_w, "wire", "SV8_Wires"),
                      (bm_foot, "concrete", "SV8_PoleFootings")):
        bm.normal_update()
        objs.append(mesh_object(nm, bm, [MAT[m]]))
    print("utility poles", len(poles), "spans", spans)
    return objs


def export(objs_all, report):
    kd = kdtree.KDTree(N)
    for i, smp in enumerate(S):
        kd.insert(Vector((smp["p"][0], -smp["p"][2], 0.0)), i)
    kd.balance()
    exp_col = collection("SV8_Export", world_col)
    for o in list(exp_col.objects):
        bpy.data.objects.remove(o, do_unlink=True)
    CH = 100.0
    nch = int(L_ROAD // CH) + 1
    # split every source mesh by material and by 100 m chunk (face centre station)
    buckets = {}
    tris_coll = []
    tris_barrier = []   # Phase 8.3: steel and concrete the car slides along (own body, low friction)
    BARRIERS = ("SV8_Guardrail", "SV8_GuardrailPost", "SV8_RetainingWall", "SV8_PoleConcrete", "SV8_SleeveYellow", "SV8_SleeveBlack")
    for ob in objs_all:
        me = ob.data
        mats = [m.name if m else "none" for m in me.materials]
        for poly in me.polygons:
            c = ob.matrix_world @ poly.center
            ch = min(nch - 1, int(station_of(c, kd) // CH))
            mname = mats[poly.material_index] if poly.material_index < len(mats) else "none"
            if ob.name.startswith("SV8_RoadBaked") and near_end(c) and \
                    max(end_offset(ob.matrix_world @ me.vertices[k].co) for k in poly.vertices) > END_CUT[0] + 1e-3:
                continue   # the plaza takes over from here
            if mname in ("SV8_LineWhite", "SV8_LineYellow") and ob.name.startswith("SV8_RoadBaked"):
                # no end caps: MRoadGen closes the outline across the road at both ends (the
                # junction and the plaza continue the asphalt there)
                a0 = (c.x - S[0]["p"][0]) * S[0]["t"][0] + (-c.y - S[0]["p"][2]) * S[0]["t"][1]
                a1 = (c.x - S[-1]["p"][0]) * S[-1]["t"][0] + (-c.y - S[-1]["p"][2]) * S[-1]["t"][1]
                if (a0 < 0.7 and near_end(c, 0)) or (a1 > -4.0 and near_end(c)):   # the outline's rounded end turns across the road: the edge lines stop short of the plaza
                    continue
            buckets.setdefault((ch, mname), []).append((ob, poly.index))
    for (ch, mname), polys in sorted(buckets.items()):
        bm = bmesh.new()
        uvl = bm.loops.layers.uv.new("UVMap")
        vmap = {}
        for ob, pi in polys:
            me = ob.data
            poly = me.polygons[pi]
            src_uv = me.uv_layers.active.data if me.uv_layers.active else None
            vs = []
            for li in poly.loop_indices:
                vi = me.loops[li].vertex_index
                key = (ob.name, vi, tuple(round(c, 4) for c in (src_uv[li].uv if src_uv else (0, 0))))
                if key not in vmap:
                    vmap[key] = bm.verts.new(ob.matrix_world @ me.vertices[vi].co)
                vs.append((vmap[key], src_uv[li].uv if src_uv else (0, 0)))
            try:
                f = bm.faces.new([v for v, _ in vs])
            except ValueError:
                continue
            for loop, (_, uv) in zip(f.loops, vs):
                loop[uvl].uv = uv
        bm.normal_update()
        name = "%s_c%02d" % (mname, ch)
        me2 = bpy.data.meshes.new(name)
        bm.to_mesh(me2); bm.free()
        me2.materials.append(bpy.data.materials[mname])
        o2 = bpy.data.objects.new(name, me2)
        exp_col.objects.link(o2)
        # collision: everything solid except the painted lines (they lie on the asphalt)
        if not mname.startswith("SV8_Line") and mname not in ("SV8_Wire", "SV8_Insulator", "SV8_PoleSteel"):
            mw = o2.matrix_world
            dst = tris_barrier if mname in BARRIERS else tris_coll
            for p in me2.polygons:
                vv = [mw @ me2.vertices[k].co for k in p.vertices]
                for k in range(1, len(vv) - 1):
                    dst.append((vv[0], vv[k], vv[k + 1]))
    report["export_objects"] = len(exp_col.objects)
    report["collision_triangles"] = len(tris_coll)
    report["barrier_triangles"] = len(tris_barrier)
    # coverage check: every metre of the road must have asphalt in the export (a dropped chunk
    # once left 85 m of the first hairpin without a surface)
    have = set()
    for (ch, mname), polys in buckets.items():
        if mname == "SV8_Asphalt":
            for ob, pi in polys:
                have.add(int(station_of(ob.matrix_world @ ob.data.polygons[pi].center, kd)))
    gaps = [k for k in range(1, int(L_ROAD) - 4) if k not in have]
    report["stations_without_asphalt"] = gaps
    if gaps:
        print("ERROR: no asphalt at %d stations, e.g." % len(gaps), gaps[:20])
    # glTF
    bpy.ops.object.select_all(action="DESELECT")
    for o in exp_col.objects:
        o.select_set(True)
    bpy.context.view_layer.objects.active = exp_col.objects[0]
    out = os.path.join(EXP, "road.glb")
    bpy.ops.export_scene.gltf(filepath=out, export_format="GLB", use_selection=True, export_apply=True, export_yup=True,
                              export_texcoords=True, export_normals=True, export_materials="EXPORT", export_image_format="NONE" if False else "AUTO")
    # collision soups (OpenGL axes): the surfaces, and the roadside barriers
    for fname, tl in (("road_collision.bin", tris_coll), ("road_barriers.bin", tris_barrier)):
        with open(os.path.join(EXP, fname), "wb") as f:
            f.write(struct.pack("<I", len(tl)))
            for t in tl:
                for v in t:
                    f.write(struct.pack("<3f", v.x, v.z, -v.y))
    print("exported", out, "objects", len(exp_col.objects), "collision tris", len(tris_coll))


report = {}
center = build_centerline()
gen = build_mroadgen(center)
baked = bake_road(gen)
ext = []
ext += build_ditches()
ext += build_walls()
ext += build_guardrails()
ext.append(build_junction())
ext += build_plaza()
ext += build_summit()
ext += build_layby()
ext += build_bridge()
ext += build_shed()
ext += build_utility_poles()
export([baked] + ext, report)
json.dump(report, open(os.path.join(EXP, "road_report.json"), "w"), indent=1)
print("REPORT", report)
if "--save" in args:
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(ROOT, "world", "blender", "MRoadGen_SmartVilla_work.blend"))
    print("saved working blend")
