"""Layout validation for the Smart Villa (Blender 5.x, background mode).

Reads export/villa_layout.json (written by the OpenGL application at start-up) and checks
every placed model against the floors, terrain, architecture and the other models:

  * floating   - the bottom of a model is more than 3 cm above whatever supports it
                 (walkable floor, terrain, a collider top, or another model's top for decor);
                 pendants must instead hang from a ceiling (top at a slab underside)
  * sunk       - the bottom is more than 5 cm below a floor that covers its whole footprint
  * clash      - furniture whose box penetrates architecture (walls, glazing) by > 3 cm
  * overlap    - two furniture models whose real meshes intersect: candidate pairs from the
                 bounding boxes, then an exact triangle test (mathutils BVHTree.overlap) on
                 the imported GLB meshes placed with the same transform as the engine
                 (chairs tucked under a table have overlapping boxes but no mesh contact)

Writes export/layout_validation.json and export/layout_plan.png (top-down plan: architecture
grey, floors light, models coloured by category, problems red).

  blender -b --factory-startup --python tools/blender/validate_layout.py -- <project dir>
"""
import bpy, json, math, os, sys
import numpy as np
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

ROOT = sys.argv[sys.argv.index("--") + 1] if "--" in sys.argv else "."
LAYOUT = os.path.join(ROOT, "export", "villa_layout.json")
L = json.load(open(LAYOUT, encoding="utf-8"))
models = L["models"]
CEILINGS = (3.2, 6.6)                       # slab undersides (VillaInternal.h C1, C2)
HANGING = ("pendant",)                       # file names of models that hang from a ceiling
EPS_FLOAT, EPS_SINK, EPS_CLASH = 0.03, 0.05, 0.03
SOLID = ("furniture", "outdoor")             # categories checked for clashes / overlaps

def bmin(m): return Vector(m["bounds_min"])
def bmax(m): return Vector(m["bounds_max"])

def xz_overlap(a0, a1, b0, b1, pad=0.0):
    return a0.x < b1.x - pad and a1.x > b0.x + pad and a0.z < b1.z - pad and a1.z > b0.z + pad

# ---- terrain (bilinear on the exported 1 m grid) ------------------------------------
T = L["terrain"]; TN = T["n"]; TH = np.array(T["heights"]).reshape(TN, TN)
def terrain(x, z):
    u = min(max((x - T["x0"]) / T["step"], 0), TN - 1.001); v = min(max((z - T["z0"]) / T["step"], 0), TN - 1.001)
    i, j = int(u), int(v); fu, fv = u - i, v - j
    return (TH[j, i] * (1 - fu) * (1 - fv) + TH[j, i + 1] * fu * (1 - fv) + TH[j + 1, i] * (1 - fu) * fv + TH[j + 1, i + 1] * fu * fv)

walk = [(Vector(a), Vector(b)) for a, b in L["walk_surfaces"]]
model_names = {os.path.basename(m["file"]) for m in models}
arch = [(Vector(c["min"]), Vector(c["max"]), c["name"]) for c in L["colliders"] if c["name"] not in model_names]

issues = []
def issue(kind, m, detail):
    issues.append({"kind": kind, "file": m["file"], "position": m["position"], "detail": detail})

# ---- floating / sunk ------------------------------------------------------------------
# Supports: walkable floors, every procedural box top (slabs, shelves, counters, benches),
# the terrain, and the tops of other models (decor on tables). An object is grounded if a
# support top lies within EPS of its base, or if a support passes through its base (rooted
# trees, hedges and boulders are embedded in the terrain on purpose). Wall-hung fixtures
# are grounded by a wall box they touch; pendants hang from a ceiling, directly or on a
# cord (top up to 1.2 m below the slab).
boxes = [(Vector(a), Vector(b)) for a, b in L.get("static_boxes", [])]
ROOTED = ("tree", "hedge", "rock", "plant")
WALL_HUNG = ("wc_wallhung", "vanity", "mirror")
for idx, m in enumerate(models):
    lo, hi = bmin(m), bmax(m)
    name = os.path.basename(m["file"])
    if any(h in name for h in HANGING):
        gap = min(c - hi.y for c in CEILINGS if c >= hi.y - EPS_FLOAT) if any(c >= hi.y - EPS_FLOAT for c in CEILINGS) else 99
        if gap > 1.2: issue("floating", m, "pendant top %.3f is %.2f m below the ceiling" % (hi.y, gap))
        continue
    if any(w in name for w in WALL_HUNG):
        touching = any(xz_overlap(lo - Vector((0.03, 0, 0.03)), hi + Vector((0.03, 0, 0.03)), a, b) and a.y <= lo.y and b.y >= hi.y
                       and (b.x - a.x < 0.5 or b.z - a.z < 0.5) for a, b in boxes + [(a, b) for a, b, _ in arch])
        if not touching: issue("floating", m, "wall-hung fixture does not touch a wall")
        continue
    inset = 0.02
    pts = [(0.5 * (lo.x + hi.x), 0.5 * (lo.z + hi.z)), (lo.x + inset, lo.z + inset), (hi.x - inset, lo.z + inset),
           (lo.x + inset, hi.z - inset), (hi.x - inset, hi.z - inset)]
    tops = [terrain(x, z) for x, z in pts]
    covering = []
    for a, b in walk + boxes + [(a, b) for a, b, _ in arch]:
        if xz_overlap(lo, hi, a, b, inset):
            tops.append(b.y)
            if a.x <= lo.x + inset and b.x >= hi.x - inset and a.z <= lo.z + inset and b.z >= hi.z - inset:
                covering.append(b.y)
    for j, o in enumerate(models):
        if j != idx and xz_overlap(lo, hi, bmin(o), bmax(o), inset) and bmax(o).y <= lo.y + 0.05:
            tops.append(bmax(o).y)
    rooted = m["category"] in ROOTED or "boulder" in name
    embedded = [t for t in tops if lo.y - EPS_FLOAT <= t <= (hi.y if rooted else lo.y + EPS_FLOAT)]
    if not embedded:
        below = [t for t in tops if t < lo.y]
        issue("floating", m, "base %.3f, nearest support below %.3f (gap %.3f m)" % (lo.y, max(below), lo.y - max(below)) if below
              else "base %.3f, no support found" % lo.y)
    if not rooted:
        sinking = [c for c in covering if lo.y + EPS_SINK < c < lo.y + 0.5]
        if sinking: issue("sunk", m, "base %.3f is %.3f m below a surface covering it" % (lo.y, max(sinking) - lo.y))

# ---- clashes with architecture (boxes; walls and glazing are boxes too) --------------
for m in models:
    if m["category"] not in SOLID: continue
    lo, hi = bmin(m) + Vector((0.03, 0.03, 0.03)), bmax(m) - Vector((0.03, 0.03, 0.03))
    for a, b, nm in arch:
        d = [min(hi[k], b[k]) - max(lo[k], a[k]) for k in range(3)]
        if min(d) > EPS_CLASH and b.y - a.y > 0.4:          # skip thin floor / plinth boxes
            issue("clash", m, "penetrates '%s' by %.2f m" % (nm, min(d))); break

# ---- model / model mesh overlaps -------------------------------------------------------
GL_TO_BL = Matrix(((1, 0, 0, 0), (0, 0, -1, 0), (0, 1, 0, 0), (0, 0, 0, 1)))   # glTF Y-up -> Blender Z-up
mesh_cache = {}
def local_tris(rel):
    """Triangles of a GLB in glTF (GL) model space."""
    if rel in mesh_cache: return mesh_cache[rel]
    for o in list(bpy.data.objects): bpy.data.objects.remove(o, do_unlink=True)
    bpy.ops.import_scene.gltf(filepath=os.path.join(ROOT, "assets", rel))
    verts, polys = [], []
    inv = GL_TO_BL.inverted()
    for o in bpy.data.objects:
        if o.type != "MESH": continue
        mw = inv @ o.matrix_world
        base = len(verts)
        verts += [tuple(mw @ v.co) for v in o.data.vertices]
        polys += [tuple(base + i for i in p.vertices) for p in o.data.polygons]
    mesh_cache[rel] = (verts, polys)
    return mesh_cache[rel]

def world_bvh(m):
    verts, polys = local_tris(m["file"])
    t = Matrix.Translation(Vector(m["position"])) @ Matrix.Rotation(math.radians(m["yaw_deg"]), 4, "Y") @ Matrix.Scale(m["scale"], 4)
    wv = [t @ Vector(v) for v in verts]
    # self-check: the rebuilt mesh must reproduce the engine's world bounds
    if wv:
        mn = Vector((min(v[k] for v in wv) for k in range(3))); mx = Vector((max(v[k] for v in wv) for k in range(3)))
        if (mn - bmin(m)).length > 0.03 or (mx - bmax(m)).length > 0.03: return None   # non-uniform scale etc.
    return BVHTree.FromPolygons(wv, polys)

solid = [m for m in models if m["category"] in SOLID]
bvhs, pairs_tested = {}, 0
for i in range(len(solid)):
    for j in range(i + 1, len(solid)):
        a, b = solid[i], solid[j]
        if any(min(bmax(a)[k], bmax(b)[k]) - max(bmin(a)[k], bmin(b)[k]) <= 0.005 for k in range(3)): continue
        for m in (a, b):
            if id(m) not in bvhs: bvhs[id(m)] = world_bvh(m)
        if bvhs[id(a)] is None or bvhs[id(b)] is None: continue
        pairs_tested += 1
        hits = bvhs[id(a)].overlap(bvhs[id(b)])
        if len(hits) > 4:                                   # a few touching triangles = contact
            issue("overlap", a, "mesh intersects %s at %s (%d triangle pairs)" % (b["file"], b["position"], len(hits)))

# ---- report ------------------------------------------------------------------------------
summary = {k: sum(1 for i in issues if i["kind"] == k) for k in ("floating", "sunk", "clash", "overlap")}
report = {"models": len(models), "architecture_boxes": len(arch), "mesh_pairs_tested": pairs_tested,
          "summary": summary, "issues": issues}
json.dump(report, open(os.path.join(ROOT, "export", "layout_validation.json"), "w"), indent=2)
print("VALIDATION", json.dumps(summary), "models", len(models), "mesh pairs", pairs_tested)
for i in issues: print("ISSUE", i["kind"], i["file"], i["position"], i["detail"])

# ---- top-down plan -------------------------------------------------------------------------
PPM, X0, X1, Z0, Z1 = 12, -26.0, 26.0, -38.0, 36.0
W, H = int((X1 - X0) * PPM), int((Z1 - Z0) * PPM)
img = np.zeros((H, W, 4), np.float32); img[..., 3] = 1
img[..., :3] = (0.62, 0.70, 0.50)                           # lawn
def rect(a, b, col, outline=False):
    x0 = int((a.x - X0) * PPM); x1 = int((b.x - X0) * PPM); z0 = int((a.z - Z0) * PPM); z1 = int((b.z - Z0) * PPM)
    x0, x1 = max(min(x0, x1), 0), min(max(x0, x1, x0 + 1), W); z0, z1 = max(min(z0, z1), 0), min(max(z0, z1, z0 + 1), H)
    if outline:
        img[z0:z1, x0:min(x0 + 2, W), :3] = col; img[z0:z1, max(x1 - 2, 0):x1, :3] = col
        img[z0:min(z0 + 2, H), x0:x1, :3] = col; img[max(z1 - 2, 0):z1, x0:x1, :3] = col
    else:
        img[z0:z1, x0:x1, :3] = col
for a, b in walk: rect(a, b, (0.88, 0.86, 0.80))
for a, b, _ in arch:
    if b.y - a.y > 0.4: rect(a, b, (0.30, 0.30, 0.32))
COLS = {"furniture": (0.75, 0.45, 0.20), "outdoor": (0.55, 0.35, 0.18), "decor": (0.85, 0.75, 0.35),
        "lighting": (1.0, 0.95, 0.5), "tree": (0.15, 0.40, 0.12), "hedge": (0.20, 0.45, 0.15), "plant": (0.30, 0.60, 0.25)}
for m in models: rect(bmin(m), bmax(m), COLS.get(m["category"], (0.5, 0.5, 0.8)), outline=m["category"] in ("tree",))
bad = {(i["file"], tuple(i["position"])) for i in issues}
for m in models:
    if (m["file"], tuple(m["position"])) in bad: rect(bmin(m) - Vector((0.15, 0, 0.15)), bmax(m) + Vector((0.15, 0, 0.15)), (0.9, 0.1, 0.1), True)
im = bpy.data.images.new("plan", W, H)
im.pixels[:] = img[::-1].ravel()                            # Blender images start at the bottom row; north (-Z) on top
im.filepath_raw = os.path.join(ROOT, "export", "layout_plan.png"); im.file_format = "PNG"; im.save()
print("PLAN", im.filepath_raw)
