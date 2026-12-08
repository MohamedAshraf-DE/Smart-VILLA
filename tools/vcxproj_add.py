"""Adds source files to SmartVilla.vcxproj (+ .filters) if missing.
   python -I tools/vcxproj_add.py src/physics/PhysicsWorld.cpp src/physics/PhysicsWorld.h ..."""
import os, re, sys
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
proj = os.path.join(ROOT, "SmartVilla", "SmartVilla.vcxproj"); filt = proj + ".filters"
P = open(proj, encoding="utf-8").read(); F = open(filt, encoding="utf-8").read()
for f in sys.argv[1:]:
    rel = "..\\" + f.replace("/", "\\")
    kind = "ClCompile" if f.endswith(".cpp") else "ClInclude"
    if f'Include="{rel}"' in P: continue
    first = P.index(f"<{kind} Include=")
    P = P[:first] + f'<{kind} Include="{rel}" />\n    ' + P[first:]
    folder = os.path.dirname(f).replace("/", "\\")
    if f'<Filter Include="{folder}">' not in F:
        i = F.index("<Filter Include=")
        F = F[:i] + f'<Filter Include="{folder}" />\n    ' + F[i:]
    i = F.index(f"<{kind} Include=")
    F = F[:i] + f'<{kind} Include="{rel}">\n      <Filter>{folder}</Filter>\n    </{kind}>\n    ' + F[i:]
    print("added", f)
open(proj, "w", encoding="utf-8").write(P); open(filt, "w", encoding="utf-8").write(F)
