# North road handoff and forest

The estate ends at Z = -53 m. Previously both shadow cascades changed
coverage at camera Z = -78 m. The overlap layer now covers the approach
from the estate view, blending into the moving pair by Z = -107 m.
The 4096-square static and live depth layers cost 128 MiB together.
Cached shadows still represent vegetation at rest.

The mountain trees share a height-scaled bend across bark and foliage.
Card lighting includes crown occlusion and a stable per-tree tint. The
mesh-to-card overlap spans 25.5 m on Ultra, up from 12 m. Far trees
remain crossed planes and can look flat from oblique angles.

Jolt uses tapered trunks and convex hulls from 26 extreme samples per
rock, stump or fallen log. The road uses enhanced internal edge removal.
The chassis switches to linear casts north of the estate. The hulls
approximate concavities and do not represent breakage or deformation.
An isolated flat test with an initial 28 m/s chassis velocity stopped at
the trunk, hull and thin triangle barrier and cleared the empty lane.

## Reproduction

Run from the project root with Pillow installed for the image check.

```powershell
$flags = '--mountain', '--offscreen', '--novsync', '--width', '1920', '--height', '1080'
bin/Release/SmartVilla.exe @flags --record build/roadCheck
py -3 tools/check_road_transition.py build/roadCheck
bin/Release/SmartVilla.exe @flags --benchmark 60 --label roadCheck
```

The old recording at bef9a2f changed by 21.37 levels of mean frame luma
at frame 228. The largest change over frames 185 to 266 in the updated
drive was 1.95 levels. This measures global jumps, not individual leaves.
The local comparison video includes the north approach, cockpit, bends
and a separate stationary wind toggle at 12 seconds.

| Dry mountain, Ultra, RTX 3060 Laptop | bef9a2f | Updated |
|---|---:|---:|
| Average FPS | 50.24 | 50.06 |
| 1% low FPS | 27.02 | 27.50 |
| p95 frame time (ms) | 29.85 | 28.27 |
| p99 frame time (ms) | 32.64 | 32.59 |

One run per build. Small differences can reflect run-to-run variation.
