"""BlenderKit asset search and download through BlenderKit's public REST API (the same
endpoints the official Blender add-on uses). Only FREE assets are listed or fetched; no
account, payment or authentication is used or bypassed.

  python -I tools/blenderkit.py search "<words>" [--n 24] [--sheet out.jpg]
  python -I tools/blenderkit.py fetch <assetBaseId> <local-id> [--blend]
  python -I tools/blenderkit.py fetch-manifest     # every BlenderKit asset in assets/asset_manifest.json

search prints candidates (name, licence, faces, quality rating, glTF availability) and
can write a labelled thumbnail sheet for visual comparison. fetch downloads the asset's
GLB (or .blend with --blend) into assets/downloads/blenderkit/<local-id>/ together with
meta.json (name, author, licence, page URL), which tools/write_assets_doc.py turns into
the attribution table.
"""
import io, json, os, sys, urllib.parse, urllib.request, uuid

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
API = "https://www.blenderkit.com/api/v1/"
UA = {"User-Agent": "SmartVilla-asset-tool/1.0"}


def get(url):
    with urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=60) as r:
        return r.read()


def search(words, n=24, extra=""):
    q = "%s asset_type:model is_free:true%s" % (words, extra)
    url = API + "search/?" + urllib.parse.urlencode({"query": q, "page_size": n})
    return json.loads(get(url).decode("utf-8"))["results"]


def files_of(a):
    return {f["fileType"]: f for f in a.get("files", [])}


def describe(a):
    p, r = a.get("dictParameters", {}), a.get("ratingsAverage") or {}
    f = files_of(a)
    dims = "%.2fx%.2fx%.2f" % (p.get("dimensionX", 0), p.get("dimensionY", 0), p.get("dimensionZ", 0))
    return "%-36s %-42s %-12s %8s q=%-4s %s %s %s" % (
        a["assetBaseId"], a["name"][:42], a.get("license", ""), p.get("faceCount", "?"),
        ("%.1f" % r["quality"]) if r.get("quality") else "-", "GLB" if "gltf" in f else "---",
        dims, (a.get("author") or {}).get("fullName", ""))


def sheet(results, out):
    """Thumbnails in result order (row-major, 6 per row), composed by Blender (no PIL needed)."""
    import subprocess, tempfile
    tmp = tempfile.mkdtemp(prefix="bk_")
    files = []
    for i, a in enumerate(results):
        try:
            p = os.path.join(tmp, "%02d.png" % i)
            open(p, "wb").write(get(a["thumbnailSmallUrl"]))
            files.append(p)
        except Exception as e:
            print("thumb", a["name"], e)
    blender = "C:/Program Files/Blender Foundation/Blender 5.2/blender.exe"
    subprocess.run([blender, "-b", "--factory-startup", "--python", os.path.join(ROOT, "tools", "blender", "contact_sheet.py"),
                    "--", out, "6", "256x256"] + files, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
    print("sheet:", out)


def fetch(base_id, local_id, want_blend=False):
    url = API + "search/?" + urllib.parse.urlencode({"query": "asset_base_id:%s" % base_id})
    res = json.loads(get(url).decode("utf-8"))["results"]
    if not res:
        sys.exit("asset not found: " + base_id)
    a = res[0]
    if not a.get("isFree"):
        sys.exit("not a free asset, refusing: " + a["name"])
    f = files_of(a)
    kind = "blend" if want_blend or "gltf" not in f else "gltf"
    info = json.loads(get(f[kind]["downloadUrl"] + "?scene_uuid=" + str(uuid.uuid4())).decode("utf-8"))
    out_dir = os.path.join(ROOT, "assets", "downloads", "blenderkit", local_id)
    os.makedirs(out_dir, exist_ok=True)
    ext = ".blend" if kind == "blend" else ".glb"
    path = os.path.join(out_dir, local_id + ext)
    data = get(info["filePath"])
    open(path, "wb").write(data)
    meta = {"id": local_id, "name": a.get("displayName") or a["name"], "source_name": a["name"],
            "author": (a.get("author") or {}).get("fullName", ""), "license": a.get("license"),
            "url": "https://www.blenderkit.com/get-blenderkit/%s/" % a["assetBaseId"],
            "asset_base_id": a["assetBaseId"], "file": os.path.relpath(path, ROOT).replace("\\", "/"),
            "faces": a.get("dictParameters", {}).get("faceCount"), "source": "BlenderKit"}
    json.dump(meta, open(os.path.join(out_dir, "meta.json"), "w", encoding="utf-8"), indent=1)
    print("fetched %s (%s, %.1f MB) -> %s" % (meta["name"], kind, len(data) / 1e6, meta["file"]))


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    a = sys.argv[1:]
    if a and a[0] == "search":
        n = int(a[a.index("--n") + 1]) if "--n" in a else 24
        res = search(a[1], n)
        for i, r in enumerate(res):
            print("%2d %s" % (i, describe(r)))
        if "--sheet" in a:
            sheet(res, a[a.index("--sheet") + 1])
    elif a and a[0] == "fetch":
        fetch(a[1], a[2], "--blend" in a)
    elif a and a[0] == "fetch-manifest":   # rebuild assets/downloads/blenderkit/ on a fresh checkout
        man = json.load(open(os.path.join(ROOT, "assets", "asset_manifest.json"), encoding="utf-8"))
        for e in man:
            if e.get("source") != "BlenderKit":
                continue
            if os.path.exists(os.path.join(ROOT, "assets", e["files"][0])):
                print("have", e["id"]); continue
            base = e["url"].rstrip("/").split("/")[-1]
            fetch(base, e["id"], e["files"][0].endswith(".blend"))
    else:
        print(__doc__)
