"""Phase 9: natural forest placement with Unreal's PCG framework, run offline.

  py -3.12 -I world/unreal/make_masks.py; world/unreal/run.sh import_masks.py; SV_TICK=1 world/unreal/run.sh pcg_forest.py

Builds a PCG graph (one chain per vegetation layer) over the terrain masks of the mountain road,
executes it headless and writes the surviving points to world/export/pcg/<layer>.f32:
8 floats per point: x, z (OpenGL metres), yaw (deg), seed (0..1), density, road distance (m),
slope (rise/run), moisture. world/unreal/compose_forest.py turns them into engine data.

  grid or road-spline points -> jitter -> sample masks -> slope / distance / permission filters
  -> Perlin patches -> density filter -> self-pruning by plant radius -> output (tagged)

Unreal axes: X = OpenGL x, Y = OpenGL z (both cm); the engine seats every plant on its own terrain,
so no heights are needed here. The graph is deterministic: same masks and seeds, same points.
"""
import array, json, os, time
import unreal

p = lambda *a: unreal.log("SVUE " + " ".join(str(x) for x in a))
PCG = os.path.join(os.environ["SV_ROOT"], "world", "export", "pcg")
site = json.load(open(os.path.join(PCG, "site.json")))
W, D = site["width"], site["depth"]; CX, CZ = site["x0"] + W / 2, site["z0"] + D / 2
R = 127.5

# name: source (grid cell m | None = along the road), jitter, road distance range, max slope, tall-tree mask,
#       patch size m (Perlin), patch threshold 0..1, plant radius m, seed
LAYERS = [
    ("canopy", 3.7, 1.7, (8.5, 400), 1.25, True, 60.0, 0.14, 1.45, 11),
    ("edge", 3.0, 1.3, (6.6, 18.0), 1.1, True, 20.0, 0.32, 1.6, 23),
    ("shrub", 1.9, 0.9, (5.9, 52.0), 1.35, False, 13.0, 0.40, 0.68, 37),
    ("fern", 1.25, 0.6, (6.0, 42.0), 1.4, False, 9.0, 0.40, 0.48, 41),
    ("floor", 0.95, 0.45, (5.6, 30.0), 1.5, False, 6.0, 0.28, 0.32, 53),
    ("verge", None, 0.30, (4.6, 10.5), 1.7, False, 5.0, 0.16, 0.24, 67),
    ("rock", 11.0, 5.0, (7.0, 110.0), 0.95, False, 40.0, 0.42, 1.6, 71),
    ("debris", 5.0, 2.4, (6.0, 45.0), 0.80, False, 18.0, 0.40, 0.9, 83),
]

ARGS = os.environ.get("SV_ARGS", "").split()                       # optional: [layer,layer] [timeout s]
if ARGS: LAYERS = [l for l in LAYERS if l[0] in ARGS[0].split(",")]
TIMEOUT = float(ARGS[1]) if len(ARGS) > 1 else 400

AT = unreal.AssetToolsHelpers.get_asset_tools()


def selector(cls, text):
    s = cls()
    if not s.import_text("PCGBegin(%s)PCGEnd" % text) or text not in s.export_text(): raise RuntimeError("selector " + text)
    return s


les = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem); eas = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
masks = {n: unreal.load_asset("/Game/Masks/T_" + n) for n in ("site", "site2")}
les.new_level("/Game/L_Forest_%d" % int(time.time()))
g = AT.create_asset("G_Forest_%d" % int(time.time()), "/Game", unreal.PCGGraph, unreal.PCGGraphFactory())


def node(cls, **kw):
    n, s = g.add_node_of_type(cls)
    for k, v in kw.items():
        s.set_editor_property(k, v)
    return n, s


def mask_node(name):
    """The mask as PCG texture data covering the whole site (a 2 x 2 unit plane scaled to its size)."""
    n, s = node(unreal.PCGTextureSamplerSettings, use_absolute_transform=True, synchronous_load=True,
                transform=unreal.Transform(unreal.Vector(CX * 100, CZ * 100, 0), unreal.Rotator(0, 0, 0), unreal.Vector(W * 50, D * 50, 1)))
    s.set_editor_property("texture", masks[name])
    return n


tex = {n: mask_node(n) for n in masks}


def filt(prev, attr, lo, hi):
    n, s = node(unreal.PCGAttributeFilteringRangeSettings)
    s.set_editor_property("target_attribute", selector(unreal.PCGAttributePropertyInputSelector, attr))
    for key, v in (("min_threshold", lo), ("max_threshold", hi)):
        th = s.get_editor_property(key)
        th.set_editor_property("use_constant_threshold", True)
        ty = th.get_editor_property("attribute_types")
        ty.set_editor_property("type", unreal.PCGMetadataTypes.DOUBLE); ty.set_editor_property("double_value", float(v))
        th.set_editor_property("attribute_types", ty); s.set_editor_property(key, th)
    g.add_edge(prev[0], prev[1], n, "In")
    return n, "InsideFilter"


def sample_mask(prev, name):
    n, s = node(unreal.PCGSampleTextureSettings)
    g.add_edge(prev[0], prev[1], n, "Point"); g.add_edge(tex[name], "Out", n, "BaseTexture")
    return n, "Out"


def then(prev, cls, **kw):
    n, s = node(cls, **kw)
    g.add_edge(prev[0], prev[1], n, "In")
    return n, "Out"


V = unreal.Vector
DEBUG = "debug" in ARGS


def stage(cur, name, label):
    """Debug runs also output the points after every stage, to see what a filter removes."""
    if DEBUG:
        t = then(cur, unreal.PCGAddTagSettings, tags_to_add="dbg_%s_%s" % (name, label)); g.add_edge(t[0], t[1], g.get_output_node(), "Out")
    return cur


# the road centre line as a spline actor (every 4 m): source of the verge points
road = eas.spawn_actor_from_class(unreal.Actor, V(0, 0, 0)); road.set_editor_property("tags", ["SVRoad"])
sds = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
root = sds.k2_gather_subobject_data_for_instance(road)[0]
h, _ = sds.add_new_subobject(unreal.AddNewSubobjectParams(parent_handle=root, new_class=unreal.SplineComponent))
sp = road.get_component_by_class(unreal.SplineComponent)
sp.set_spline_points([V(x * 100, z * 100, 0) for x, z in site["route"]], unreal.SplineCoordinateSpace.WORLD)
p("road spline", round(sp.get_spline_length() / 100), "m")

if DEBUG:
    for n_, t_ in tex.items(): stage((t_, "Out"), "texture", n_)
for name, cell, jit, (r0, r1), smax, tall, patch, thr, rad, seed in LAYERS:
    if cell:
        cur = node(unreal.PCGCreatePointsGridSettings, grid_extents=V(W * 50, D * 50, 50), cell_size=V(cell * 100, cell * 100, 100),
                   coordinate_space=unreal.PCGCoordinateSpace.LOCAL_COMPONENT)[0], "Out"
    else:
        a, s = node(unreal.PCGGetSplineSettings)
        sel = s.get_editor_property("actor_selector")
        sel.set_editor_property("actor_filter", unreal.PCGActorFilter.ALL_WORLD_ACTORS)
        sel.set_editor_property("actor_selection", unreal.PCGActorSelection.BY_TAG); sel.set_editor_property("actor_selection_tag", "SVRoad")
        s.set_editor_property("actor_selector", sel)
        sn, s = node(unreal.PCGSplineSamplerSettings)
        sm = s.get_editor_property("sampler_params")
        sm.set_editor_property("mode", unreal.PCGSplineSamplingMode.DISTANCE); sm.set_editor_property("distance_increment", 55.0)
        s.set_editor_property("sampler_params", sm)
        g.add_edge(a, "Out", sn, "Spline")
        merge, _ = node(unreal.PCGMergeSettings)
        for sgn in (1, -1):      # rows of points parallel to the road, 0.55 m apart, on both sides
            first = then((sn, "Out"), unreal.PCGDuplicatePointSettings, iterations=20, direction=V(0, 0, 0), output_source_point=False,
                         point_transform=unreal.Transform(V(0, sgn * 55.0, 0), unreal.Rotator(0, 0, 0), V(1, 1, 1)))
            g.add_edge(first[0], "Out", merge, "In")
        cur = merge, "Out"
    cur = then(cur, unreal.PCGTransformPointsSettings, offset_min=V(-jit * 100, -jit * 100, 0), offset_max=V(jit * 100, jit * 100, 0),
               rotation_min=unreal.Rotator(0, 0, 0), rotation_max=unreal.Rotator(0, 0, 360), absolute_rotation=True,
               scale_min=V(1, 1, 1), scale_max=V(1, 1, 1), absolute_scale=True, recompute_seed=True, seed=seed)
    stage(cur, name, "0source")
    if tall:
        cur = filt(sample_mask(cur, "site2"), "$Color.R", 0.5, 2.0)
    cur = sample_mask(cur, "site")
    stage(cur, name, "1sampled")
    cur = stage(filt(cur, "$Color.A", 0.5, 2.0), name, "2ground")
    cur = filt(cur, "$Color.R", r0 / R, min(r1 / R, 2.0)); stage(cur, name, "3road")
    cur = stage(filt(cur, "$Color.G", -1.0, smax / 2), name, "4slope")
    # the node multiplies positions by 1e-4 itself; contrast spreads the Perlin values over 0..1
    n, s = node(unreal.PCGSpatialNoiseSettings, mode=unreal.PCGSpatialNoiseMode.PERLIN2D, iterations=3, contrast=4.0, seed=seed,
                random_offset=V(100000, 100000, 0), transform=unreal.Transform(V(0, 0, 0), unreal.Rotator(0, 0, 0), V(100.0 / patch, 100.0 / patch, 1)))
    s.set_editor_property("value_target", selector(unreal.PCGAttributePropertyOutputNoSourceSelector, "$Density"))
    g.add_edge(cur[0], cur[1], n, "In"); cur = stage((n, "Out"), name, "5noise")
    cur = stage(then(cur, unreal.PCGDensityFilterSettings, lower_bound=thr, upper_bound=1.0), name, "6patches")
    cur = then(cur, unreal.PCGBoundsModifierSettings, mode=unreal.PCGBoundsModifierMode.SET, bounds_min=V(-rad * 100, -rad * 100, -50),
               bounds_max=V(rad * 100, rad * 100, 50))
    n, s = node(unreal.PCGSelfPruningSettings, seed=seed)
    prm = s.get_editor_property("parameters"); prm.set_editor_property("pruning_type", unreal.PCGSelfPruningType.ALL_EQUAL)
    s.set_editor_property("parameters", prm)
    g.add_edge(cur[0], cur[1], n, "In"); cur = n, "Out"
    cur = then(cur, unreal.PCGAddTagSettings, tags_to_add="layer_" + name)
    g.add_edge(cur[0], cur[1], g.get_output_node(), "Out")

# an unattended editor keeps the script's transaction open, which would pause PCG for ever
unreal.SystemLibrary.execute_console_command(None, "pcg.PauseExecutionWhileTransactionActive 0")
vol = eas.spawn_actor_from_class(unreal.PCGVolume, V(CX * 100, CZ * 100, 0))
vol.set_actor_scale3d(V(W, D, 10))
comp = vol.get_component_by_class(unreal.PCGComponent); comp.set_graph(g)
unreal.EditorPythonScripting.set_keep_python_script_alive(True)
start = time.time(); st = {"done": False, "n": 0, "res": None, "tries": 0}


def values(q, what, a, n):
    r = unreal.PCGPointInputRange(); r.set_editor_properties(dict(point_data=q, range_start_index=a, range_size=n))
    return getattr(unreal.PCGPointArrayData, "get_%s_values_from_range" % what)(r)


def finish():
    td = comp.get_generated_graph_output().get_editor_property("tagged_data")
    total = 0
    for t in td:
        tags = [str(x) for x in t.get_editor_property("tags")]
        dbg = next((x for x in tags if x.startswith("dbg_")), None)
        if dbg:
            q = t.get_editor_property("data").get_editor_property("data")
            if not hasattr(q, "get_num_points"):
                p(dbg, type(q).__name__, q.get_bounds().export_text(), q.export_text() if hasattr(q, "export_text") else ""); continue
            n = q.get_num_points()
            p(dbg, n, [(round(c.x, 3), round(c.y, 3), round(c.z, 3), round(c.w, 3)) for c in values(q, "color", n // 2, min(3, n - n // 2))] if n else "",
              [str(x.translation) for x in values(q, "transform", n // 2, 1)] if n else "")
            continue
        name = next((x[6:] for x in tags if x.startswith("layer_")), None)
        q = t.get_editor_property("data").get_editor_property("data")
        if not name or not hasattr(q, "get_num_points"): continue
        n = q.get_num_points(); out = array.array("f")
        B = 50000
        for a in range(0, n, B):
            m = min(B, n - a)
            T, C, S, Dn = values(q, "transform", a, m), values(q, "color", a, m), values(q, "seed", a, m), values(q, "density", a, m)
            for t_, c, s_, dn in zip(T, C, S, Dn):
                o = t_.translation
                out.extend((o.x / 100, o.y / 100, t_.rotation.rotator().yaw, (s_ & 0xFFFFFF) / 16777216.0, dn, c.x * R, c.y * 2, c.z))
        out.tofile(open(os.path.join(PCG, name + ".f32"), "wb"))
        total += n; p("layer", name, n)
    p("total", total, "in %.1f s" % (time.time() - start))


def tick(dt):
    if st["done"]: return
    try:
        st["n"] += 1
        if st["res"] is None:                                   # the new level settles for a few frames first
            if st["n"] > 30: st["res"] = unreal.get_editor_subsystem(unreal.PCGEditorSubsystem).execute_graph_instance(comp)
            return
        r = st["res"]
        if not (r.is_complete or time.time() - start > TIMEOUT): return
        if r.error and st["tries"] < 5:
            p("retry:", r.error); st.update(res=None, n=0, tries=st["tries"] + 1); return
        st["done"] = True
        p("complete", r.is_complete, r.error)
        for m in r.value: p("message", m.export_text()[:300])
        finish()
    except Exception:
        st["done"] = True; raise
    finally:
        if st["done"]:
            unreal.unregister_slate_post_tick_callback(st["h"]); unreal.EditorPythonScripting.set_keep_python_script_alive(False)


st["h"] = unreal.register_slate_post_tick_callback(tick)
