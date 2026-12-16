"""Blender half of the Phase 9 vegetation tools (background, one job per process, low memory).

  blender -b --factory-startup --python bake_blender.py -- twigs <job.npz> <out dir>       orthographic bakes of twig prototypes
  blender -b --factory-startup --python bake_blender.py -- wood <job.npz> <out.npz>        decimated trunks and branches
  blender -b --factory-startup --python bake_blender.py -- views <job.npz> <out dir>       impostor views of a finished tree
"""
import bpy, sys, os, math
import numpy as np

mode, job, out = sys.argv[sys.argv.index("--") + 1:][:3]
J = np.load(job, allow_pickle=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene


def mesh(name, P, I, UV=None, N=None, col=None):
    me = bpy.data.meshes.new(name)
    me.vertices.add(len(P)); me.vertices.foreach_set("co", np.asarray(P, np.float32).ravel())
    me.loops.add(len(I) * 3); me.loops.foreach_set("vertex_index", np.asarray(I, np.int32).ravel())
    me.polygons.add(len(I)); me.polygons.foreach_set("loop_start", np.arange(0, len(I) * 3, 3, dtype=np.int32))
    me.update(calc_edges=True)
    if UV is not None:
        l = me.uv_layers.new(name="UVMap"); l.data.foreach_set("uv", np.asarray(UV, np.float32)[np.asarray(I).ravel()].ravel())
    for key, a in (("nrm", N), ("col", col)):
        if a is not None:
            at = me.attributes.new(key, "FLOAT_VECTOR", "POINT"); at.data.foreach_set("vector", np.asarray(a, np.float32).ravel())
    o = bpy.data.objects.new(name, me); sc.collection.objects.link(o)
    return o


def image(path, colour=False):
    im = bpy.data.images.load(path); im.colorspace_settings.name = "sRGB" if colour else "Non-Color"
    return im


def emit_material(name, what, base, alpha, cull=False, basis=None, gain_attr=False):
    """what: 'albedo' (texture, linear), 'normal' (geometry normal attribute in the bake frame, 0..1)."""
    m = bpy.data.materials.new(name); m.use_nodes = True; nt = m.node_tree; nt.nodes.clear(); L = nt.links.new
    out_ = nt.nodes.new("ShaderNodeOutputMaterial"); em = nt.nodes.new("ShaderNodeEmission"); tr = nt.nodes.new("ShaderNodeBsdfTransparent"); mx = nt.nodes.new("ShaderNodeMixShader")
    if what == "albedo":
        t = nt.nodes.new("ShaderNodeTexImage"); t.image = image(base, True); c = t.outputs["Color"]
        if gain_attr:
            a = nt.nodes.new("ShaderNodeAttribute"); a.attribute_name = "col"; v = nt.nodes.new("ShaderNodeVectorMath"); v.operation = "MULTIPLY"
            L(c, v.inputs[0]); L(a.outputs["Vector"], v.inputs[1]); c = v.outputs[0]
        L(c, em.inputs["Color"])
    else:
        a = nt.nodes.new("ShaderNodeAttribute"); a.attribute_name = "nrm"
        # needles are two-sided: the visible side's normal faces the camera (+z of the bake frame)
        geo = nt.nodes.new("ShaderNodeSeparateXYZ"); L(a.outputs["Vector"], geo.inputs[0])
        sg = nt.nodes.new("ShaderNodeMath"); sg.operation = "SIGN"; L(geo.outputs["Z"], sg.inputs[0])
        sc_ = nt.nodes.new("ShaderNodeVectorMath"); sc_.operation = "SCALE"; L(a.outputs["Vector"], sc_.inputs[0]); L(sg.outputs[0], sc_.inputs["Scale"])
        ma = nt.nodes.new("ShaderNodeVectorMath"); ma.operation = "MULTIPLY_ADD"; ma.inputs[1].default_value = (.5, .5, .5); ma.inputs[2].default_value = (.5, .5, .5)
        L(sc_.outputs[0], ma.inputs[0]); L(ma.outputs[0], em.inputs["Color"])
    if alpha:
        t = nt.nodes.new("ShaderNodeTexImage"); t.image = image(alpha)
        g = nt.nodes.new("ShaderNodeMath"); g.operation = "GREATER_THAN"; g.inputs[1].default_value = 0.4
        L(t.outputs["Alpha" if alpha.endswith("#a") else "Color"], g.inputs[0]); L(g.outputs[0], mx.inputs["Fac"])
    else:
        mx.inputs["Fac"].default_value = 1.0
    L(tr.outputs[0], mx.inputs[1]); L(em.outputs[0], mx.inputs[2]); L(mx.outputs[0], out_.inputs["Surface"])
    m.surface_render_method = "DITHERED"
    return m


def setup(samples=32):
    sc.render.engine = "BLENDER_EEVEE"; sc.eevee.taa_render_samples = samples
    sc.render.film_transparent = True; sc.view_settings.view_transform = "Raw"; sc.render.dither_intensity = 0.0
    sc.render.image_settings.file_format = "OPEN_EXR"; sc.render.image_settings.color_mode = "RGBA"; sc.render.image_settings.color_depth = "16"
    sc.render.image_settings.exr_codec = "ZIP"
    cam = bpy.data.objects.new("cam", bpy.data.cameras.new("cam")); sc.collection.objects.link(cam); cam.data.type = "ORTHO"; sc.camera = cam
    cam.data.clip_start = 0.01; cam.data.clip_end = 1000.0
    return cam


def shoot(cam, path, w, h, cx, cy, sx):
    """View along -z, x right, y up; the frame is sx metres wide."""
    cam.location = (cx, cy, 200.0); cam.rotation_euler = (0, 0, 0)
    sc.render.resolution_x, sc.render.resolution_y, sc.render.resolution_percentage = int(w), int(h), 100
    cam.data.sensor_fit = "HORIZONTAL"; cam.data.ortho_scale = sx; sc.render.filepath = path
    bpy.ops.render.render(write_still=True)


if mode == "twigs":
    cam = setup()
    mats = [emit_material("a", "albedo", str(J["base"]), str(J["alpha"])), emit_material("n", "normal", None, str(J["alpha"]))]
    for k in range(int(J["count"])):
        o = mesh("t%d" % k, J["P%d" % k], np.arange(len(J["P%d" % k])).reshape(-1, 3), J["UV%d" % k], J["N%d" % k])
        w, h, cx, cy, sx = J["view%d" % k]
        for m, what in zip(mats, ("albedo", "normal")):
            o.data.materials.clear(); o.data.materials.append(m)
            shoot(cam, os.path.join(out, "t%d_%s.exr" % (k, what)), w, h, cx, cy, sx)
        bpy.data.objects.remove(o, do_unlink=True)
elif mode == "wood":
    R = {}
    for k in range(int(J["count"])):
        o = mesh("w%d" % k, J["P%d" % k], J["I%d" % k], J["UV%d" % k]); bpy.context.view_layer.objects.active = o; o.select_set(True)
        import bmesh
        bm = bmesh.new(); bm.from_mesh(o.data); bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5); bm.to_mesh(o.data); bm.free()
        if float(J["ratio%d" % k]) < 1.0:
            md = o.modifiers.new("d", "DECIMATE"); md.ratio = float(J["ratio%d" % k]); bpy.ops.object.modifier_apply(modifier=md.name)
        me = o.data; me.calc_loop_triangles(); n = len(me.loop_triangles)
        tri = np.empty(n * 3, np.int32); me.loop_triangles.foreach_get("loops", tri)
        vi = np.empty(len(me.loops), np.int32); me.loops.foreach_get("vertex_index", vi)
        co = np.empty(len(me.vertices) * 3, np.float32); me.vertices.foreach_get("co", co); nn = np.empty(len(me.vertices) * 3, np.float32); me.vertices.foreach_get("normal", nn)
        uv = np.empty(len(me.loops) * 2, np.float32); me.uv_layers[0].data.foreach_get("uv", uv)
        soup = np.c_[co.reshape(-1, 3)[vi[tri]], nn.reshape(-1, 3)[vi[tri]], uv.reshape(-1, 2)[tri]]
        u, inv = np.unique(soup.round(6), axis=0, return_inverse=True)
        R["P%d" % k], R["N%d" % k], R["UV%d" % k], R["I%d" % k] = u[:, :3], u[:, 3:6], u[:, 6:], inv.reshape(-1, 3)
        bpy.data.objects.remove(o, do_unlink=True)
    np.savez(out, **R)
elif mode == "views":
    cam = setup(24); W, H, cx, cy, sx = J["frame"]; n = int(J["count"]); views = J["angles"]
    mats = {(k, w): emit_material("%s%d" % (w, k), w, str(J["base%d" % k]), str(J["alpha%d" % k]) or None, gain_attr=w == "albedo") for k in range(n) for w in ("albedo", "normal")}
    for v, ang in enumerate(views):
        c, s = math.cos(ang), math.sin(ang); M = np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]])     # glTF axes: turn the tree about y, look along -z
        obs = [mesh("p%d" % k, J["P%d" % k] @ M.T, J["I%d" % k], J["UV%d" % k], J["N%d" % k] @ M.T, J["C%d" % k]) for k in range(n)]
        for w in ("albedo", "normal"):
            for k, o in enumerate(obs): o.data.materials.clear(); o.data.materials.append(mats[(k, w)])
            shoot(cam, os.path.join(out, "v%d_%s.exr" % (v, w)), W, H, cx, cy, sx)
        for o in obs: bpy.data.objects.remove(o, do_unlink=True)
print("P9BAKE done", mode)
