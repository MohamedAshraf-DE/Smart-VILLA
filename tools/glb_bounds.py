"""Print the world-space bounding box of a glTF/GLB (node transforms applied).
Usage: py -3.12 -I tools/glb_bounds.py file.glb [...]"""
import json, struct, sys, os
import numpy as np

def load(path):
    if path.endswith(".glb"):
        b = open(path, "rb").read(); n = struct.unpack("<I", b[12:16])[0]
        return json.loads(b[20:20 + n])
    return json.load(open(path, encoding="utf-8"))

def mat(nd):
    if "matrix" in nd: return np.array(nd["matrix"], dtype=float).reshape(4, 4).T
    t = np.array(nd.get("translation", [0, 0, 0])); r = nd.get("rotation", [0, 0, 0, 1]); s = np.array(nd.get("scale", [1, 1, 1]))
    x, y, z, w = r
    R = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                  [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                  [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    M = np.eye(4); M[:3, :3] = R * s; M[:3, 3] = t; return M

for path in sys.argv[1:]:
    j = load(path); lo, hi = np.full(3, 1e9), np.full(3, -1e9)
    def walk(i, P):
        global lo, hi
        nd = j["nodes"][i]; M = P @ mat(nd)
        if "mesh" in nd:
            for p in j["meshes"][nd["mesh"]]["primitives"]:
                a = j["accessors"][p["attributes"]["POSITION"]]
                for c in np.array(np.meshgrid(*zip(a["min"], a["max"]))).T.reshape(-1, 3):
                    w = M @ np.append(c, 1); lo[:] = np.minimum(lo, w[:3]); hi[:] = np.maximum(hi, w[:3])
        for ch in nd.get("children", []): walk(ch, M)
    for root in j["scenes"][j.get("scene", 0)]["nodes"]: walk(root, np.eye(4))
    print(f"{os.path.basename(path):40s} min {np.round(lo, 3)} max {np.round(hi, 3)}")
