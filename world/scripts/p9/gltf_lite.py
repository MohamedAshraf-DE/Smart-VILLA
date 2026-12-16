"""Minimal glTF reader (numpy) and GLB writer for the Phase 9 vegetation tools."""
import json, os, struct
import numpy as np

CT = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
NC = dict(SCALAR=1, VEC2=2, VEC3=3, VEC4=4, MAT4=16)


class Gltf:
    """Memory-mapped .gltf: attributes of a primitive as numpy arrays."""
    def __init__(self, path):
        self.g = json.load(open(path, encoding="utf-8")); self.dir = os.path.dirname(path)
        self.b = [np.memmap(os.path.join(self.dir, b["uri"]), np.uint8, "r") for b in self.g["buffers"]]

    def acc(self, i):
        a = self.g["accessors"][i]; v = self.g["bufferViews"][a["bufferView"]]
        t = CT[a["componentType"]]; n = NC[a["type"]]; size = n * np.dtype(t).itemsize
        o = v.get("byteOffset", 0) + a.get("byteOffset", 0)
        assert v.get("byteStride", size) == size, "interleaved buffers are not supported"
        return np.frombuffer(self.b[v["buffer"]][o:o + a["count"] * size], t).reshape(a["count"], n)

    def mesh(self, node):
        """[(material name, {P, N, UV, I})] of a node (translation dropped: every variant stands at its origin)."""
        out = []
        for pr in self.g["meshes"][node["mesh"]]["primitives"]:
            at = pr["attributes"]
            tc = self.g["materials"][pr["material"]].get("pbrMetallicRoughness", {}).get("baseColorTexture", {}).get("texCoord", 0) if "material" in pr else 0
            if tc: at = dict(at, TEXCOORD_0=at["TEXCOORD_%d" % tc])     # baked atlases use a second UV set
            if "TEXCOORD_0" not in at: at = dict(at, TEXCOORD_0=None)
            out.append((self.g["materials"][pr["material"]]["name"], dict(
                P=self.acc(at["POSITION"]).astype(np.float32), N=self.acc(at["NORMAL"]).astype(np.float32),
                UV=self.acc(at["TEXCOORD_0"]).astype(np.float32) if at["TEXCOORD_0"] is not None else None, I=self.acc(pr["indices"]).reshape(-1, 3).astype(np.int64))))
        return out


def write_glb(path, parts, images):
    """parts: [(material dict(name, base, normal, rough, mask, color, double), dict(P, N, UV, I[, W0, W1]))]; images: {key: uri relative to the GLB}.
    W0 (n, 2) and W1 (n, 2) and W2 (n, 2) become TEXCOORD_1..3: the wind data (see wind_data.py)."""
    js = dict(asset=dict(version="2.0", generator="SmartVilla p9"), scene=0, scenes=[dict(nodes=[0])], nodes=[dict(mesh=0, name="asset")],
              meshes=[dict(primitives=[])], materials=[], accessors=[], bufferViews=[], buffers=[], textures=[], images=[], samplers=[dict(wrapS=10497, wrapT=10497)])
    blob = bytearray()

    def view(data, target=None):
        while len(blob) % 4: blob.append(0)
        v = dict(buffer=0, byteOffset=len(blob), byteLength=len(data))
        if target: v["target"] = target
        blob.extend(data); js["bufferViews"].append(v)
        return len(js["bufferViews"]) - 1

    def acc(a, ty, target):
        a = np.ascontiguousarray(a); d = dict(bufferView=view(a.tobytes(), target), componentType=5125 if a.dtype == np.uint32 else 5126, count=len(a), type=ty)
        if ty == "VEC3": d["min"] = a.min(0).tolist(); d["max"] = a.max(0).tolist()
        js["accessors"].append(d)
        return len(js["accessors"]) - 1

    tex = {}

    def texture(key):
        if key not in tex:
            js["images"].append(dict(uri=images[key]))          # external: every level and variant shares one texture
            js["textures"].append(dict(source=len(js["images"]) - 1, sampler=0)); tex[key] = len(js["textures"]) - 1
        return dict(index=tex[key])

    for mat, m in parts:
        if not len(m["I"]): continue
        pbr = dict(baseColorFactor=list(mat.get("color", (1, 1, 1))) + [1.0], metallicFactor=0.0, roughnessFactor=mat.get("rough", 0.85))
        if mat.get("base"): pbr["baseColorTexture"] = texture(mat["base"])
        if mat.get("arm"): pbr["metallicRoughnessTexture"] = texture(mat["arm"]); pbr["roughnessFactor"] = 1.0
        d = dict(name=mat["name"], pbrMetallicRoughness=pbr, doubleSided=bool(mat.get("double")))
        if mat.get("normal"): d["normalTexture"] = texture(mat["normal"])
        if mat.get("mask"): d["alphaMode"] = "MASK"; d["alphaCutoff"] = 0.5
        js["materials"].append(d)
        at = dict(POSITION=acc(m["P"].astype(np.float32), "VEC3", 34962), NORMAL=acc(m["N"].astype(np.float32), "VEC3", 34962),
                  TEXCOORD_0=acc(m["UV"].astype(np.float32), "VEC2", 34962))
        for k in range(3):
            if "W%d" % k in m: at["TEXCOORD_%d" % (k + 1)] = acc(m["W%d" % k].astype(np.float32), "VEC2", 34962)
        js["meshes"][0]["primitives"].append(dict(attributes=at, indices=acc(m["I"].astype(np.uint32).ravel()[:, None], "SCALAR", 34963), material=len(js["materials"]) - 1))
    if not js["images"]: del js["images"], js["textures"], js["samplers"]
    js["buffers"] = [dict(byteLength=len(blob))]
    j = json.dumps(js, separators=(",", ":")).encode(); j += b" " * (-len(j) % 4)
    while len(blob) % 4: blob.append(0)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(j) + 8 + len(blob)) + struct.pack("<II", len(j), 0x4E4F534A) + j)
        f.write(struct.pack("<II", len(blob), 0x004E4942) + blob)
