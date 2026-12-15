"""Print a structural report of a .blend: collections, objects, modifiers (Geometry Nodes inputs),
node groups (nodes, interface), materials and images.

  blender -b <file.blend> --python world/scripts/inspect_blend.py -- [--nodes GROUPNAME]
"""
import bpy, sys

args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
detail = args[args.index("--nodes") + 1] if "--nodes" in args else None


def walk(col, depth=0):
    print("  " * depth + "[C] %s (%d objs)" % (col.name, len(col.objects)))
    for o in col.objects:
        mods = ", ".join("%s:%s%s" % (m.type, m.name, ("<" + m.node_group.name + ">") if m.type == "NODES" and m.node_group else "")
                         for m in o.modifiers)
        print("  " * depth + "   - %-34s %-10s data=%s mods=[%s] loc=(%.1f,%.1f,%.1f) hide=%s" % (
            o.name, o.type, o.data.name if o.data else None, mods, *o.location, o.hide_render))
    for c in col.children:
        walk(c, depth + 1)


if detail:
    g = bpy.data.node_groups[detail]
    print("GROUP", g.name, g.bl_idname)
    for it in g.interface.items_tree:
        print("  IF", getattr(it, "in_out", "-"), it.item_type, it.name, getattr(it, "socket_type", ""),
              getattr(it, "default_value", "") if hasattr(it, "default_value") else "")
    for n in g.nodes:
        extra = ""
        if n.type == "GROUP" and n.node_tree:
            extra = " -> " + n.node_tree.name
        print("  N %-28s %-30s%s" % (n.name, n.bl_idname, extra))
    for l in g.links:
        print("  L %s.%s -> %s.%s" % (l.from_node.name, l.from_socket.name, l.to_node.name, l.to_socket.name))
    sys.exit(0)

print("SCENES", [s.name for s in bpy.data.scenes], "unit", bpy.context.scene.unit_settings.system,
      bpy.context.scene.unit_settings.scale_length)
for s in bpy.data.scenes:
    print("== SCENE", s.name)
    walk(s.collection)
print("== NODE GROUPS")
for g in bpy.data.node_groups:
    print("  %-40s %-22s nodes=%-4d users=%d" % (g.name, g.bl_idname, len(g.nodes), g.users))
print("== OBJECT MODIFIER INPUTS")
for o in bpy.data.objects:
    for m in o.modifiers:
        if m.type == "NODES" and m.node_group:
            vals = []
            for it in m.node_group.interface.items_tree:
                if getattr(it, "in_out", "") == "INPUT" and it.item_type == "SOCKET":
                    try:
                        v = m[it.identifier]
                    except Exception:
                        v = '?'
                    try:
                        v = tuple(v) if hasattr(v, "__len__") and not isinstance(v, str) else v
                    except Exception:
                        pass
                    if hasattr(v, "name"):
                        v = v.name
                    vals.append("%s=%s" % (it.name, v))
            print("  %s / %s <%s>: %s" % (o.name, m.name, m.node_group.name, "; ".join(map(str, vals))))
print("== MATERIALS")
for m in bpy.data.materials:
    imgs = [n.image.name for n in (m.node_tree.nodes if m.node_tree else []) if n.type == "TEX_IMAGE" and n.image]
    print("  %-36s users=%d imgs=%s" % (m.name, m.users, imgs))
print("== IMAGES")
for i in bpy.data.images:
    print("  %-40s %s %s packed=%s" % (i.name, tuple(i.size), i.filepath, bool(i.packed_file)))
print("== MESHES", len(bpy.data.meshes), "CURVES", len(bpy.data.curves))
for c in bpy.data.curves:
    print("  curve", c.name, c.dimensions, [(s.type, len(s.points) + len(s.bezier_points)) for s in c.splines][:6])
