"""
author_furniture.py - Blender background script that AUTHORS the villa's modern
furniture, bathroom fixtures, outdoor furniture and clipped plants (our own assets,
no third-party geometry except the CC0 Poly Haven leaves used for topiary/hedges).

Why authored: free libraries offer mostly classical/vintage furniture, which does not
fit a contemporary villa. Every piece here is built from bevelled primitives (soft,
manufactured-looking edges), with real-world dimensions taken from common product
sizes (seat height 0.42-0.45 m, table height 0.75 m, king bed 1.93 x 2.03 m ...).

Conventions (shared with the OpenGL loader and the future Unity port):
  * metres, origin at the centre of the footprint on the floor (z = 0 in Blender)
  * the front of each piece faces Blender -Y  ->  +Z in OpenGL / glTF
  * material names start with "SV_": the renderer replaces them with its shared PBR
    material library (one texture set per material for the whole villa)
  * UVs: cube projection in metres (1 UV unit = 1 m), tiling is set per material

Run:
  blender -b --factory-startup --python tools/blender/author_furniture.py -- <project_root> [names...]
"""
import bpy, bmesh, sys, os, math, random, json
from mathutils import Vector, Matrix, Euler

argv = sys.argv[sys.argv.index('--') + 1:]
root = argv[0]
only = set(argv[1:])
out_dir = os.path.join(root, 'assets', 'models', 'authored')
os.makedirs(out_dir, exist_ok=True)

# preview colours only (the renderer uses its own material library)
PREVIEW = {
    'SV_boucle': (0.80, 0.77, 0.71), 'SV_linen': (0.86, 0.84, 0.80), 'SV_linen_grey': (0.55, 0.54, 0.52),
    'SV_velvet_taupe': (0.42, 0.36, 0.31), 'SV_velvet_olive': (0.33, 0.34, 0.24), 'SV_leather_cognac': (0.45, 0.25, 0.13),
    'SV_leather_cream': (0.82, 0.78, 0.70), 'SV_oak': (0.62, 0.48, 0.33), 'SV_walnut': (0.33, 0.22, 0.15),
    'SV_teak': (0.52, 0.36, 0.22), 'SV_travertine': (0.82, 0.76, 0.66), 'SV_marble_white': (0.90, 0.89, 0.87),
    'SV_metal_black': (0.04, 0.04, 0.04), 'SV_brass': (0.80, 0.62, 0.35), 'SV_steel': (0.75, 0.75, 0.75),
    'SV_ceramic_white': (0.92, 0.92, 0.90), 'SV_cushion_outdoor': (0.86, 0.84, 0.79), 'SV_rope': (0.70, 0.64, 0.55),
    'SV_planter_white': (0.86, 0.85, 0.82), 'SV_planter_dark': (0.12, 0.12, 0.12), 'SV_soil': (0.12, 0.09, 0.07),
    'SV_glass_opal': (0.95, 0.94, 0.90), 'SV_lamp_shade': (0.93, 0.90, 0.84), 'SV_concrete': (0.62, 0.61, 0.58),
    'SV_mirror': (0.9, 0.9, 0.9), 'SV_hedge_core': (0.05, 0.09, 0.03), 'SV_emissive_warm': (1.0, 0.8, 0.55),
}


# ---------------------------------------------------------------------------------- helpers
def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def mat(name):
    m = bpy.data.materials.get(name)
    if m is None:
        m = bpy.data.materials.new(name)
        m.use_nodes = True
        bsdf = m.node_tree.nodes.get('Principled BSDF')
        c = PREVIEW.get(name, (0.8, 0.8, 0.8))
        bsdf.inputs['Base Color'].default_value = (c[0], c[1], c[2], 1.0)
        if name in ('SV_metal_black', 'SV_brass', 'SV_steel', 'SV_mirror'):
            bsdf.inputs['Metallic'].default_value = 1.0
            bsdf.inputs['Roughness'].default_value = 0.3
    return m


def finish(o, material, bevel=0.0, segments=3, shade_smooth=True):
    """assign material, bevel edges (soft manufactured edges), cube-project UVs in metres"""
    o.data.materials.clear()
    o.data.materials.append(mat(material))
    bpy.context.view_layer.objects.active = o
    for ob in bpy.context.selected_objects:
        ob.select_set(False)
    o.select_set(True)
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    if bevel > 0:
        b = o.modifiers.new('bevel', 'BEVEL')
        b.width = bevel
        b.segments = segments
        b.limit_method = 'ANGLE'
        b.harden_normals = False
        bpy.ops.object.modifier_apply(modifier=b.name)
    if shade_smooth:
        bpy.ops.object.shade_auto_smooth(angle=math.radians(35))
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.cube_project(cube_size=1.0, scale_to_bounds=False)
    bpy.ops.object.mode_set(mode='OBJECT')
    return o


def box(size, loc, material, bevel=0.0, segments=3, rot=(0, 0, 0)):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=loc, rotation=rot)
    o = bpy.context.active_object
    o.scale = size
    return finish(o, material, bevel, segments)


def cyl(radius, depth, loc, material, verts=48, bevel=0.0, rot=(0, 0, 0), segments=3):
    bpy.ops.mesh.primitive_cylinder_add(radius=radius, depth=depth, vertices=verts, location=loc, rotation=rot)
    o = bpy.context.active_object
    return finish(o, material, bevel, segments)


def sphere(radius, loc, material, scale=(1, 1, 1), segs=32):
    bpy.ops.mesh.primitive_uv_sphere_add(radius=radius, location=loc, segments=segs, ring_count=segs // 2)
    o = bpy.context.active_object
    o.scale = scale
    return finish(o, material)


def torus(major, minor, loc, material, rot=(0, 0, 0)):
    bpy.ops.mesh.primitive_torus_add(major_radius=major, minor_radius=minor, location=loc, rotation=rot,
                                     major_segments=64, minor_segments=16)
    return finish(bpy.context.active_object, material)


def cushion(size, loc, material, puff=0.035, rot=(0, 0, 0)):
    """upholstered cushion: rounded box with slightly domed faces"""
    o = box(size, loc, material, bevel=min(0.045, min(size) * 0.35), segments=4, rot=rot)
    # dome the top/bottom a little (soft fill)
    me = o.data
    cz = loc[2]
    hx, hy = size[0] / 2, size[1] / 2
    for v in me.vertices:
        fx = 1 - min(1, abs(v.co.x - loc[0]) / max(hx, 1e-3)) ** 2
        fy = 1 - min(1, abs(v.co.y - loc[1]) / max(hy, 1e-3)) ** 2
        d = puff * fx * fy
        v.co.z += d if v.co.z > cz else -d * 0.3
    return o


def legs(xs, ys, h, r, material, taper=0.8, z0=0.0):
    out = []
    for x in xs:
        for y in ys:
            bpy.ops.mesh.primitive_cone_add(radius1=r * taper, radius2=r, depth=h, vertices=24, location=(x, y, z0 + h / 2))
            out.append(finish(bpy.context.active_object, material))
    return out


def export(name, note=''):
    objs = [o for o in bpy.context.scene.objects if o.type == 'MESH']
    tris = 0
    for o in objs:
        o.data.calc_loop_triangles()
        tris += len(o.data.loop_triangles)
    # join everything into one object (materials stay as separate primitives)
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.object.join()
    o = bpy.context.active_object
    o.name = name
    mn = Vector((min(v.co.x for v in o.data.vertices), min(v.co.y for v in o.data.vertices), min(v.co.z for v in o.data.vertices)))
    mx = Vector((max(v.co.x for v in o.data.vertices), max(v.co.y for v in o.data.vertices), max(v.co.z for v in o.data.vertices)))
    path = os.path.join(out_dir, name + '.glb')
    bpy.ops.export_scene.gltf(filepath=path, export_format='GLB', export_yup=True, export_apply=True,
                              export_materials='EXPORT', export_image_format='AUTO')
    REPORT[name] = dict(file='models/authored/%s.glb' % name, triangles=tris,
                        size_m=[round(mx.x - mn.x, 3), round(mx.y - mn.y, 3), round(mx.z - mn.z, 3)],
                        min_z=round(mn.z, 4), note=note)
    print('AUTHORED %-22s %7d tris  %s' % (name, tris, REPORT[name]['size_m']))


REPORT = {}
BUILDERS = {}


def builder(fn):
    BUILDERS[fn.__name__] = fn
    return fn


# ---------------------------------------------------------------------------------- living
@builder
def sofa_sectional():
    """L-shaped low sectional, 3.4 x 2.5 m, boucle; chaise on the right"""
    W, D, seatH = 3.4, 1.05, 0.42
    # recessed plinth: 50 mm inset, from the floor (z 0) up to the upholstered base (z 0.17)
    box((W - 0.1, D - 0.1, 0.17), (0, 0, 0.085), 'SV_metal_black', bevel=0.01)
    box((1.05 - 0.1, 2.5 - D, 0.17), (W / 2 - 0.525, -(2.5 - D) / 2 - D / 2 + 0.05, 0.085), 'SV_metal_black', bevel=0.01)
    box((W, D, 0.2), (0, 0, 0.27), 'SV_boucle', bevel=0.04, segments=4)                 # base
    box((1.05, 2.5 - D, 0.2), (W / 2 - 0.525, -(2.5 - D) / 2 - D / 2, 0.27), 'SV_boucle', bevel=0.04, segments=4)
    for i in range(3):                                                                     # seat cushions
        cushion((0.76, 0.82, 0.14), (-W / 2 + 0.2 + 0.39 + i * 0.78, -0.08, seatH - 0.0), 'SV_boucle')
    cushion((0.98, 1.65, 0.14), (W / 2 - 0.525, -(2.5 - D) / 2 - 0.4, seatH), 'SV_boucle')   # chaise
    box((W - 1.05, 0.22, 0.42), (-1.05 / 2, D / 2 - 0.11, 0.55), 'SV_boucle', bevel=0.06, segments=4)   # back
    box((0.22, D, 0.24), (-W / 2 + 0.11, 0, 0.49), 'SV_boucle', bevel=0.07, segments=4)  # arm
    for i in range(3):
        cushion((0.7, 0.2, 0.42), (-W / 2 + 0.6 + i * 0.75, D / 2 - 0.3, 0.68), 'SV_boucle', rot=(math.radians(-12), 0, 0))
    cushion((0.45, 0.14, 0.42), (-0.2, D / 2 - 0.42, 0.62), 'SV_velvet_olive', rot=(math.radians(-14), 0, math.radians(8)))
    cushion((0.45, 0.14, 0.42), (-1.45, D / 2 - 0.42, 0.62), 'SV_linen_grey', rot=(math.radians(-14), 0, math.radians(-6)))
    export('sofa_sectional', 'boucle sectional with chaise (right), 3.4 x 2.5 m')


@builder
def sofa_straight():
    W, D = 2.6, 1.0
    box((W - 0.1, D - 0.1, 0.1), (0, 0, 0.05), 'SV_metal_black', bevel=0.01)
    box((W, D, 0.22), (0, 0, 0.2), 'SV_boucle', bevel=0.05, segments=4)
    for i in range(2):
        cushion((W / 2 - 0.25, 0.78, 0.15), (-W / 4 + 0.0 + i * W / 2 - (0.0), -0.08, 0.38), 'SV_boucle')
    box((W, 0.24, 0.38), (0, D / 2 - 0.12, 0.5), 'SV_boucle', bevel=0.07, segments=4)
    for s in (-1, 1):
        box((0.24, D, 0.3), (s * (W / 2 - 0.12), 0, 0.42), 'SV_boucle', bevel=0.08, segments=4)
    for i in range(2):
        cushion((W / 2 - 0.35, 0.2, 0.42), (-W / 4 + i * W / 2, D / 2 - 0.32, 0.6), 'SV_boucle', rot=(math.radians(-12), 0, 0))
    export('sofa_straight', '2.6 m three-seat sofa')


@builder
def lounge_chair():
    """curved velvet lounge chair (barrel back), 0.82 x 0.8 m"""
    cyl(0.40, 0.08, (0, 0, 0.05), 'SV_brass', verts=64, bevel=0.01)
    cushion((0.66, 0.6, 0.14), (0, -0.06, 0.32), 'SV_velvet_taupe')
    box((0.7, 0.62, 0.18), (0, -0.02, 0.18), 'SV_velvet_taupe', bevel=0.05, segments=4)
    bpy.ops.mesh.primitive_cylinder_add(radius=0.41, depth=0.5, vertices=64, location=(0, 0.02, 0.5))
    o = bpy.context.active_object
    bm = bmesh.new(); bm.from_mesh(o.data)
    bmesh.ops.delete(bm, geom=[f for f in bm.faces if f.calc_center_median().y < -0.05], context='FACES')
    bm.to_mesh(o.data); bm.free()
    s = o.modifiers.new('solid', 'SOLIDIFY'); s.thickness = 0.12
    bpy.context.view_layer.objects.active = o
    bpy.ops.object.modifier_apply(modifier=s.name)
    finish(o, 'SV_velvet_taupe', bevel=0.04, segments=4)
    export('lounge_chair', 'barrel-back velvet lounge chair on a brass disc base')


@builder
def coffee_table_travertine():
    """two round travertine drums (nesting), 1.1 m and 0.7 m"""
    cyl(0.55, 0.34, (-0.15, 0, 0.17), 'SV_travertine', verts=96, bevel=0.012)
    cyl(0.36, 0.26, (0.55, -0.35, 0.13), 'SV_travertine', verts=96, bevel=0.012)
    export('coffee_table_travertine', 'nesting travertine drum tables')


@builder
def side_table():
    cyl(0.24, 0.02, (0, 0, 0.53), 'SV_marble_white', verts=64, bevel=0.004)
    cyl(0.025, 0.5, (0, 0, 0.27), 'SV_brass', verts=24)
    cyl(0.18, 0.02, (0, 0, 0.01), 'SV_brass', verts=64, bevel=0.004)
    export('side_table', 'marble-top pedestal side table')


@builder
def floor_lamp():
    """tripod floor lamp with a linen drum shade (light source at 1.45 m)"""
    for i in range(3):
        a = i * 2 * math.pi / 3
        bpy.ops.mesh.primitive_cylinder_add(radius=0.011, depth=1.42, vertices=12,
                                            location=(math.cos(a) * 0.12, math.sin(a) * 0.12, 0.68),
                                            rotation=(math.sin(a) * 0.17, -math.cos(a) * 0.17, 0))
        finish(bpy.context.active_object, 'SV_oak')
    bpy.ops.mesh.primitive_cylinder_add(radius=0.24, depth=0.32, vertices=64, location=(0, 0, 1.5))
    o = bpy.context.active_object
    bm = bmesh.new(); bm.from_mesh(o.data)
    bmesh.ops.delete(bm, geom=[f for f in bm.faces if abs(f.normal.z) > 0.9], context='FACES')
    bm.to_mesh(o.data); bm.free()
    s = o.modifiers.new('solid', 'SOLIDIFY'); s.thickness = 0.004
    bpy.context.view_layer.objects.active = o
    bpy.ops.object.modifier_apply(modifier=s.name)
    finish(o, 'SV_lamp_shade')
    sphere(0.05, (0, 0, 1.47), 'SV_emissive_warm')
    export('floor_lamp', 'tripod oak floor lamp, linen shade, bulb at 1.47 m')


@builder
def console_low():
    """low media / console unit 2.4 x 0.45 x 0.5, walnut with fluted fronts"""
    box((2.4, 0.45, 0.42), (0, 0, 0.29), 'SV_walnut', bevel=0.006)
    for i in range(40):
        x = -1.17 + i * 0.06
        cyl(0.018, 0.36, (x, -0.226, 0.29), 'SV_walnut', verts=12, rot=(0, 0, 0))
    box((2.3, 0.38, 0.08), (0, 0.02, 0.04), 'SV_metal_black')
    export('console_low', 'fluted walnut media console')


# ---------------------------------------------------------------------------------- dining / kitchen
@builder
def dining_table():
    """oak table 2.8 x 1.1 m on two slab legs"""
    box((2.8, 1.1, 0.045), (0, 0, 0.7275), 'SV_oak', bevel=0.006)
    for s in (-1, 1):
        box((0.08, 0.85, 0.705), (s * 0.95, 0, 0.3525), 'SV_oak', bevel=0.004)
    box((1.9, 0.06, 0.08), (0, 0, 0.62), 'SV_oak', bevel=0.003)
    export('dining_table', 'oak dining table 2.8 x 1.1 m, seats 8')


@builder
def dining_chair():
    """upholstered dining chair, leather seat/back, oak legs (seat 0.46 m)"""
    legs([-0.21, 0.21], [-0.2, 0.2], 0.44, 0.017, 'SV_oak', taper=0.7)
    cushion((0.48, 0.47, 0.07), (0, -0.01, 0.47), 'SV_leather_cream', puff=0.012)
    box((0.48, 0.06, 0.4), (0, 0.22, 0.74), 'SV_leather_cream', bevel=0.025, segments=4, rot=(math.radians(-8), 0, 0))
    export('dining_chair', 'leather dining chair, oak legs')


@builder
def bar_stool():
    """counter stool, seat 0.65 m"""
    cyl(0.2, 0.012, (0, 0, 0.006), 'SV_metal_black', verts=48)
    cyl(0.022, 0.6, (0, 0, 0.31), 'SV_metal_black', verts=16)
    torus(0.17, 0.008, (0, 0, 0.25), 'SV_metal_black')
    cushion((0.42, 0.4, 0.07), (0, 0, 0.64), 'SV_leather_cognac', puff=0.012)
    box((0.42, 0.05, 0.2), (0, 0.2, 0.78), 'SV_leather_cognac', bevel=0.02, segments=3)
    export('bar_stool', 'leather counter stool')


@builder
def pendant_globe():
    """opal glass globe pendant (hung from its top; origin at the ceiling, hanging down)"""
    cyl(0.06, 0.02, (0, 0, -0.01), 'SV_brass', verts=32)
    cyl(0.003, 0.7, (0, 0, -0.37), 'SV_metal_black', verts=8)
    sphere(0.16, (0, 0, -0.86), 'SV_glass_opal', segs=48)
    export('pendant_globe', 'opal globe pendant, drop 1.02 m (origin at ceiling)')


@builder
def pendant_linear():
    """linear brass pendant for the dining table (1.6 m), origin at the ceiling"""
    for s in (-1, 1):
        cyl(0.002, 1.0, (s * 0.65, 0, -0.5), 'SV_metal_black', verts=6)
    box((1.6, 0.06, 0.05), (0, 0, -1.03), 'SV_brass', bevel=0.004)
    box((1.56, 0.04, 0.004), (0, 0, -1.057), 'SV_emissive_warm')
    export('pendant_linear', 'linear LED pendant 1.6 m, drop 1.06 m (origin at ceiling)')


# ---------------------------------------------------------------------------------- bedroom
@builder
def bed_king():
    """king bed 1.93 x 2.03 m mattress, upholstered platform + tall headboard"""
    W, L = 2.1, 2.2
    box((W, L, 0.3), (0, 0.0, 0.2), 'SV_velvet_taupe', bevel=0.04, segments=4)
    box((W - 0.1, L - 0.1, 0.06), (0, 0, 0.03), 'SV_metal_black')
    cushion((1.93, 2.03, 0.24), (0, -0.03, 0.46), 'SV_linen', puff=0.02)                        # mattress + duvet
    cushion((1.97, 1.45, 0.06), (0, -0.33, 0.6), 'SV_linen', puff=0.03)                          # duvet top
    cushion((2.0, 0.5, 0.05), (0, -0.85, 0.62), 'SV_linen_grey', puff=0.01)                      # throw
    for x in (-0.48, 0.48):
        cushion((0.75, 0.4, 0.17), (x, 0.72, 0.66), 'SV_linen', rot=(math.radians(-25), 0, 0))
    for x in (-0.3, 0.3):
        cushion((0.5, 0.14, 0.4), (x, 0.6, 0.72), 'SV_velvet_olive', rot=(math.radians(-15), 0, 0))
    box((2.6, 0.14, 1.25), (0, L / 2 + 0.07, 0.625), 'SV_velvet_taupe', bevel=0.05, segments=4)     # headboard
    for i in range(7):
        box((0.36, 0.03, 1.1), (-1.08 + i * 0.36, L / 2 - 0.01, 0.67), 'SV_velvet_taupe', bevel=0.012)   # channel tufting
    export('bed_king', 'upholstered king bed with channel-tufted headboard')


@builder
def nightstand():
    box((0.55, 0.42, 0.42), (0, 0, 0.32), 'SV_walnut', bevel=0.008)
    box((0.5, 0.01, 0.002), (0, -0.211, 0.32), 'SV_brass')
    box((0.45, 0.35, 0.11), (0, 0, 0.055), 'SV_metal_black')
    export('nightstand', 'floating-look walnut nightstand')


@builder
def bench_ottoman():
    cushion((1.5, 0.45, 0.16), (0, 0, 0.38), 'SV_velvet_olive', puff=0.015)
    box((1.46, 0.42, 0.3), (0, 0, 0.16), 'SV_oak', bevel=0.006)
    export('bench_ottoman', 'bed-end bench')


# ---------------------------------------------------------------------------------- bathroom
@builder
def bathtub():
    """freestanding oval bathtub 1.75 x 0.82 x 0.58 m (solid surface)"""
    bpy.ops.mesh.primitive_uv_sphere_add(radius=1.0, segments=96, ring_count=48)
    o = bpy.context.active_object
    o.scale = (0.875, 0.41, 0.62)
    bpy.ops.object.transform_apply(scale=True)
    bm = bmesh.new(); bm.from_mesh(o.data)
    bmesh.ops.delete(bm, geom=[v for v in bm.verts if v.co.z > 0.0], context='VERTS')
    bm.to_mesh(o.data); bm.free()
    for v in o.data.vertices:        # flatten the bottom into a footprint
        v.co.z = max(v.co.z, -0.58)
    o.location.z = 0.58
    s = o.modifiers.new('solid', 'SOLIDIFY'); s.thickness = 0.035
    bpy.context.view_layer.objects.active = o
    bpy.ops.object.modifier_apply(modifier=s.name)
    finish(o, 'SV_ceramic_white')
    bpy.ops.mesh.primitive_cylinder_add(radius=1.0, depth=0.01, vertices=96, location=(0, 0, 0.42))
    w = bpy.context.active_object
    w.scale = (0.80, 0.36, 1.0)
    finish(w, 'SV_ceramic_white')
    export('bathtub', 'freestanding oval tub 1.75 x 0.82 m')


def pipe(points, radius, material, name='pipe'):
    """a bent tube through the given points (spouts, handles): a bevelled poly curve -> mesh"""
    cu = bpy.data.curves.new(name, 'CURVE')
    cu.dimensions = '3D'
    cu.bevel_depth = radius
    cu.bevel_resolution = 6
    cu.use_fill_caps = True
    sp = cu.splines.new('POLY')
    sp.points.add(len(points) - 1)
    for i, p in enumerate(points):
        sp.points[i].co = (p[0], p[1], p[2], 1.0)
    o = bpy.data.objects.new(name, cu)
    bpy.context.collection.objects.link(o)
    for ob in bpy.context.selected_objects:
        ob.select_set(False)
    bpy.context.view_layer.objects.active = o
    o.select_set(True)
    bpy.ops.object.convert(target='MESH')
    return finish(o, material)


@builder
def tub_filler():
    """Phase 6: floor-mounted freestanding tub filler, brushed steel (1.04 m). Column on a
    round floor plate, gooseneck spout reaching 0.26 m towards -X (over the tub rim),
    single-lever mixer and a hand shower in a cradle on the +X side."""
    cyl(0.065, 0.012, (0, 0, 0.006), 'SV_steel', verts=64, bevel=0.004)
    cyl(0.021, 0.86, (0, 0, 0.012 + 0.43), 'SV_steel', verts=40)
    R, cx, cz = 0.13, -0.13, 0.872                      # spout: half circle over the top, then down
    arc = [(cx + R * math.cos(a), 0.0, cz + R * math.sin(a)) for a in [math.radians(d) for d in range(0, 181, 10)]]
    pipe([(0, 0, 0.86)] + arc + [(cx - R, 0, cz - 0.05)], 0.017, 'SV_steel', 'spout')
    cyl(0.019, 0.022, (cx - R, 0, cz - 0.06), 'SV_steel', verts=32, bevel=0.002)          # aerator
    cyl(0.024, 0.07, (0, 0, 0.80), 'SV_steel', verts=40, bevel=0.003)                    # mixer body
    box((0.10, 0.012, 0.010), (0.06, 0, 0.83), 'SV_steel', bevel=0.003, rot=(0, math.radians(-12), 0))   # lever
    box((0.05, 0.016, 0.03), (0.042, 0, 0.55), 'SV_steel', bevel=0.004)                  # hand shower cradle
    cyl(0.017, 0.20, (0.075, 0, 0.56), 'SV_steel', verts=32, bevel=0.002)               # handset
    cyl(0.028, 0.03, (0.075, 0, 0.675), 'SV_steel', verts=40, bevel=0.004)              # its head
    export('tub_filler', 'floor-mounted freestanding tub filler, brushed steel')


@builder
def tub_drain():
    """Phase 6: bath waste, brushed steel cap with dark slots (72 mm)"""
    cyl(0.036, 0.006, (0, 0, 0.003), 'SV_steel', verts=64, bevel=0.0025)
    for y in (-0.016, -0.008, 0.0, 0.008, 0.016):
        half = math.sqrt(max(0.0, 0.026 ** 2 - y ** 2))
        box((2 * half, 0.0035, 0.0016), (0, y, 0.0061), 'SV_metal_black')
    export('tub_drain', 'bath waste cap, brushed steel with slots')


@builder
def vanity_double():
    """floating oak vanity 1.6 m with marble top and two vessel basins"""
    box((1.6, 0.52, 0.42), (0, 0, 0.62), 'SV_oak', bevel=0.005)
    box((1.62, 0.54, 0.025), (0, 0, 0.8425), 'SV_marble_white', bevel=0.003)
    for x in (-0.42, 0.42):
        bpy.ops.mesh.primitive_uv_sphere_add(radius=1.0, segments=64, ring_count=32, location=(x, -0.03, 0.855))
        o = bpy.context.active_object
        o.scale = (0.22, 0.22, 0.14)
        bpy.ops.object.transform_apply(location=False, scale=True)
        bm = bmesh.new(); bm.from_mesh(o.data)
        bmesh.ops.delete(bm, geom=[v for v in bm.verts if v.co.z < 0.0], context='VERTS')
        bm.to_mesh(o.data); bm.free()
        for v in o.data.vertices:
            v.co.z = -v.co.z
        o.location.z = 0.855 + 0.14
        s = o.modifiers.new('solid', 'SOLIDIFY'); s.thickness = 0.012
        bpy.context.view_layer.objects.active = o
        bpy.ops.object.modifier_apply(modifier=s.name)
        finish(o, 'SV_ceramic_white')
        cyl(0.012, 0.28, (x, 0.2, 1.0), 'SV_brass', verts=16)
        cyl(0.009, 0.16, (x, 0.13, 1.13), 'SV_brass', verts=16, rot=(math.radians(90), 0, 0))
    export('vanity_double', 'floating oak double vanity (top at 0.855 m)')


@builder
def wc_wallhung():
    box((0.36, 0.53, 0.33), (0, -0.04, 0.42), 'SV_ceramic_white', bevel=0.09, segments=6)
    box((0.36, 0.5, 0.025), (0, -0.04, 0.6), 'SV_ceramic_white', bevel=0.01)
    box((0.24, 0.02, 0.16), (0, 0.24, 1.0), 'SV_metal_black', bevel=0.004)
    export('wc_wallhung', 'wall-hung WC with flush plate')


# ---------------------------------------------------------------------------------- outdoor
@builder
def sun_lounger():
    """teak sun lounger 2.0 x 0.75 m, backrest raised"""
    box((0.75, 2.0, 0.05), (0, 0, 0.3), 'SV_teak', bevel=0.008)
    for x in (-0.33, 0.33):
        for y in (-0.9, 0.9):
            box((0.06, 0.06, 0.28), (x, y, 0.14), 'SV_teak', bevel=0.006)
    cushion((0.7, 1.3, 0.07), (0, -0.33, 0.36), 'SV_cushion_outdoor', puff=0.012)
    cushion((0.7, 0.68, 0.07), (0, 0.62, 0.56), 'SV_cushion_outdoor', puff=0.012, rot=(math.radians(35), 0, 0))
    box((0.72, 0.7, 0.04), (0, 0.66, 0.5), 'SV_teak', bevel=0.006, rot=(math.radians(35), 0, 0))
    cushion((0.4, 0.16, 0.14), (0, 0.72, 0.8), 'SV_linen_grey', rot=(math.radians(35), 0, 0))
    export('sun_lounger', 'teak sun lounger with cushions')


@builder
def outdoor_sofa():
    W, D = 2.3, 0.95
    box((W, D, 0.24), (0, 0, 0.18), 'SV_teak', bevel=0.012)
    for s in (-1, 1):
        box((0.12, D, 0.6), (s * (W / 2 - 0.06), 0, 0.3), 'SV_teak', bevel=0.012)
    box((W, 0.1, 0.62), (0, D / 2 - 0.05, 0.31), 'SV_teak', bevel=0.012)
    for i in range(2):
        cushion((W / 2 - 0.15, 0.78, 0.14), (-W / 4 + 0.02 + i * (W / 2 - 0.04), -0.04, 0.37), 'SV_cushion_outdoor')
        cushion((W / 2 - 0.2, 0.18, 0.4), (-W / 4 + i * W / 2, D / 2 - 0.2, 0.62), 'SV_cushion_outdoor', rot=(math.radians(-10), 0, 0))
    cushion((0.45, 0.14, 0.45), (0.65, D / 2 - 0.35, 0.6), 'SV_rope', rot=(math.radians(-15), 0, math.radians(10)))
    export('outdoor_sofa', 'teak outdoor sofa with all-weather cushions')


@builder
def outdoor_armchair():
    W, D = 0.85, 0.9
    box((W, D, 0.24), (0, 0, 0.18), 'SV_teak', bevel=0.012)
    for s in (-1, 1):
        box((0.1, D, 0.58), (s * (W / 2 - 0.05), 0, 0.29), 'SV_teak', bevel=0.012)
    box((W, 0.1, 0.62), (0, D / 2 - 0.05, 0.31), 'SV_teak', bevel=0.012)
    cushion((W - 0.2, 0.72, 0.14), (0, -0.04, 0.37), 'SV_cushion_outdoor')
    cushion((W - 0.25, 0.18, 0.4), (0, D / 2 - 0.2, 0.62), 'SV_cushion_outdoor', rot=(math.radians(-10), 0, 0))
    export('outdoor_armchair', 'teak outdoor armchair')


@builder
def outdoor_coffee_table():
    box((1.2, 0.7, 0.04), (0, 0, 0.36), 'SV_teak', bevel=0.006)
    for i in range(9):
        box((1.2, 0.05, 0.02), (0, -0.3 + i * 0.075, 0.37), 'SV_teak', bevel=0.004)
    for x in (-0.55, 0.55):
        box((0.06, 0.66, 0.34), (x, 0, 0.17), 'SV_teak', bevel=0.006)
    export('outdoor_coffee_table', 'teak slatted coffee table')


@builder
def outdoor_dining_table():
    box((2.4, 1.0, 0.04), (0, 0, 0.73), 'SV_concrete', bevel=0.008)
    for x in (-1.05, 1.05):
        for y in (-0.4, 0.4):
            box((0.07, 0.07, 0.71), (x, y, 0.355), 'SV_metal_black', bevel=0.004)
    export('outdoor_dining_table', 'concrete-top outdoor dining table 2.4 m')


@builder
def outdoor_dining_chair():
    legs([-0.24, 0.24], [-0.22, 0.24], 0.44, 0.013, 'SV_metal_black', taper=1.0)
    box((0.52, 0.5, 0.03), (0, 0, 0.45), 'SV_teak', bevel=0.005)
    cushion((0.48, 0.46, 0.05), (0, -0.01, 0.48), 'SV_cushion_outdoor', puff=0.01)
    for i in range(7):
        x = -0.21 + i * 0.07
        cyl(0.006, 0.36, (x, 0.25, 0.65), 'SV_rope', verts=8)
    box((0.52, 0.03, 0.04), (0, 0.25, 0.84), 'SV_teak', bevel=0.005)
    export('outdoor_dining_chair', 'outdoor chair, teak + rope back')


# ---------------------------------------------------------------------------------- planting
LEAF_ISLANDS = []


def load_leaf_islands():
    """Leaf geometry from the CC0 Poly Haven island_tree_01 (modelled leaves with their
    texture) - reused to dress clipped topiary and hedges with real leaves."""
    if LEAF_ISLANDS:
        return
    path = os.path.join(root, 'assets', 'models', 'island_tree_01', 'island_tree_01.gltf')
    bpy.ops.import_scene.gltf(filepath=path)
    src = None
    for o in bpy.context.scene.objects:
        if o.type == 'MESH':
            for i, s in enumerate(o.material_slots):
                if s.material and 'leaves' in s.material.name:
                    src = (o, i)
    o, slot = src
    me = o.data
    bm = bmesh.new(); bm.from_mesh(me)
    bm.faces.ensure_lookup_table()
    uv = bm.loops.layers.uv.active
    seen = set()
    rnd = random.Random(3)
    faces = [f for f in bm.faces if f.material_index == slot]
    rnd.shuffle(faces)
    for f in faces:
        if f.index in seen or len(LEAF_ISLANDS) >= 160:
            continue
        island = []; stack = [f]; seen.add(f.index)
        while stack:
            c = stack.pop(); island.append(c)
            for e in c.edges:
                for n in e.link_faces:
                    if n.index not in seen and n.material_index == slot:
                        seen.add(n.index); stack.append(n)
        if len(island) > 40:
            continue
        verts = {v for fc in island for v in fc.verts}
        ctr = sum((o.matrix_world @ v.co for v in verts), Vector()) / len(verts)
        tri = []
        for fc in island:
            loops = list(fc.loops)
            for k in range(1, len(loops) - 1):
                for L in (loops[0], loops[k], loops[k + 1]):
                    tri.append(((o.matrix_world @ L.vert.co) - ctr, L[uv].uv.copy()))
        size = max((p.length for p, _ in tri), default=0)
        if 0.02 < size < 0.25:
            LEAF_ISLANDS.append((tri, size))
    bm.free()
    LEAF_MAT[0] = o.material_slots[slot].material
    LEAF_MAT[0].name = 'SV_leaves_clipped'
    for ob in list(bpy.context.scene.objects):
        bpy.data.objects.remove(ob)


LEAF_MAT = [None]


def leaf_shell(name, sample, count, seed, scale=1.0):
    """scatter leaf islands over a surface: sample() -> (position, normal)"""
    rnd = random.Random(seed)
    verts, faces, uvs = [], [], []
    for _ in range(count):
        p, n = sample(rnd)
        tri, size = LEAF_ISLANDS[rnd.randrange(len(LEAF_ISLANDS))]
        s = scale * 0.07 / size * rnd.uniform(0.8, 1.25)
        z = Vector(n).normalized()
        t = z.orthogonal().normalized()
        t.rotate(Matrix.Rotation(rnd.uniform(0, 6.283), 3, z))
        b = z.cross(t)
        tilt = Matrix.Rotation(rnd.uniform(-0.6, 0.6), 3, t)
        R = tilt @ Matrix((t, b, z)).transposed()
        base = len(verts)
        for i, (q, w) in enumerate(tri):
            verts.append(Vector(p) + R @ (q * s) + z * 0.01)
            uvs.append(w)
        for i in range(0, len(tri), 3):
            faces.append((base + i, base + i + 1, base + i + 2))
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(v) for v in verts], [], faces)
    uvl = me.uv_layers.new(name='UVMap')
    for poly in me.polygons:
        for li in poly.loop_indices:
            uvl.data[li].uv = uvs[me.loops[li].vertex_index]
    me.materials.append(LEAF_MAT[0])
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    return ob


@builder
def topiary_ball_planter():
    """tall white planter (0.55 x 0.55 x 0.9 m) with a clipped ball (0.9 m)"""
    load_leaf_islands()
    box((0.55, 0.55, 0.9), (0, 0, 0.45), 'SV_planter_white', bevel=0.012)
    box((0.5, 0.5, 0.02), (0, 0, 0.89), 'SV_soil')
    cyl(0.03, 0.35, (0, 0, 1.05), 'SV_walnut', verts=10)
    sphere(0.4, (0, 0, 1.5), 'SV_hedge_core', segs=24)

    def samp(rnd):
        d = Vector((rnd.gauss(0, 1), rnd.gauss(0, 1), rnd.gauss(0, 1))).normalized()
        return (Vector((0, 0, 1.5)) + d * 0.43, d)
    leaf_shell('topiary_leaves', samp, 2600, 5)
    export('topiary_ball_planter', 'white planter with clipped ball (leaves: Poly Haven island_tree_01, CC0)')


def _hedge(name, count, scale, note):
    """clipped hedge module 2.0 x 0.8 x 1.2 m (tile end-to-end along a boundary)"""
    load_leaf_islands()
    L, W, H = 2.0, 0.8, 1.2
    box((L - 0.1, W - 0.12, H - 0.1), (0, 0, (H - 0.1) / 2), 'SV_hedge_core')

    def samp(rnd):
        # pick a face weighted by area: top + 2 long sides (+ small ends)
        r = rnd.random()
        if r < 0.3:
            return (Vector((rnd.uniform(-L / 2, L / 2), rnd.uniform(-W / 2, W / 2), H)), Vector((0, 0, 1)))
        if r < 0.92:
            s = 1 if r < 0.61 else -1
            return (Vector((rnd.uniform(-L / 2, L / 2), s * W / 2, rnd.uniform(0.05, H))), Vector((0, s, 0)))
        s = 1 if r < 0.96 else -1
        return (Vector((s * L / 2, rnd.uniform(-W / 2, W / 2), rnd.uniform(0.05, H))), Vector((s, 0, 0)))
    leaf_shell('hedge_leaves', samp, count, 9, scale=scale)
    export(name, note)


@builder
def hedge_block():
    _hedge('hedge_block', 5200, 1.0, 'clipped hedge module 2 m (leaves: Poly Haven island_tree_01, CC0)')


@builder
def hedge_block_lod1():
    _hedge('hedge_block_lod1', 1100, 2.1, 'hedge module LOD1 (fewer, larger leaves)')


@builder
def hedge_block_lod2():
    _hedge('hedge_block_lod2', 260, 4.0, 'hedge module LOD2 (silhouette only)')


@builder
def planter_trough():
    """long dark planter trough 1.8 x 0.45 x 0.55 with clipped grass-like fill"""
    load_leaf_islands()
    box((1.8, 0.45, 0.55), (0, 0, 0.275), 'SV_planter_dark', bevel=0.008)
    box((1.74, 0.39, 0.02), (0, 0, 0.53), 'SV_soil')

    def samp(rnd):
        return (Vector((rnd.uniform(-0.82, 0.82), rnd.uniform(-0.17, 0.17), 0.55 + rnd.uniform(0.02, 0.32))),
                Vector((rnd.gauss(0, 0.4), rnd.gauss(0, 0.4), 1)).normalized())
    leaf_shell('trough_leaves', samp, 1500, 13, scale=0.9)
    export('planter_trough', 'dark trough planter with dense planting')


for name, fn in BUILDERS.items():
    if only and name not in only:
        continue
    reset()
    LEAF_ISLANDS.clear()
    fn()

rep = os.path.join(out_dir, 'authored_report.json')
old = json.load(open(rep, encoding='utf-8')) if os.path.exists(rep) else {}
old.update(REPORT)
json.dump(old, open(rep, 'w', encoding='utf-8'), indent=2)
print('AUTHOR_DONE %d assets' % len(REPORT))
