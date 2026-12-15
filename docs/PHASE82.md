# Phase 8.2 temporal resolve

Distant leaf cards overlap at subpixel scales. Small changes in camera position
change the covered MSAA samples, so apparent canopy density varies even with
fixed LOD and no wind. The renderer now accumulates jittered 4x MSAA resolves
before exposure, bloom and UI. The single-sample prepass tracks previous poses
and wind. The HDR history stores linear depth in alpha and supplies SSR.
Depth tests reject disocclusions and marked rain streaks. Glass, water and lawn blades
use the underlying opaque motion, so fast reflections and fine edges can still
show residual shimmer or softness.

## Gate follow-up

The original drive missed two wind-dependent artifacts at rest. Different
arithmetic in the current and previous wind paths could change the hashed
phase, so TAA pulled leaf colour across the sky. Both clip positions now
use precise arithmetic. Gusts shift flutter phase without multiplying a
varying frequency by total elapsed time. The distant tree meshes also
contain opposite-wound, coincident quads with different normals. Drawing
both two-sided made the visible lighting alternate as they moved. Culling
the redundant back faces removes the stripes and leaves a lighter canopy.

The local comparison `deliverables/phase82_gate_fix.mp4` pairs dd6324e
with the fix, both with wind, 4x MSAA and TAA. An isolated capture used
a 62 degree FOV at (9.8, 1.6, -10.85), yaw 5.5, pitch 2.5 and a 52 s wind
clock. Each segment uses 36 warm-up frames and 96 measured frames at
60 Hz, shown at half speed. Mean absolute changes in 8-bit luma between
consecutive uncompressed frames are listed below. Coordinates are relative
to the top left of the 1920 x 1080 render.

| Region (x, y, width, height) | Stationary, old / new | Forward 0.24 m/s | Forward 9 m/s |
|---|---:|---:|---:|
| Distant trees (820, 365, 165, 85) | 3.29 / 0.16 | 3.56 / 0.16 | 4.92 / 0.48 |
| Right tree (1215, 220, 103, 209) | 3.96 / 1.82 | 3.94 / 1.83 | 7.21 / 8.08 |

These values include real movement. Fine leaves still shimmer in motion.
At 9 m/s, matching 48-pixel tiles on the old frames in a nearby right
tree crop (1180, 230, 144, 96) gave 3.38 / 3.50 after integer alignment.
The updated 60 s dry mountain benchmark measured 50.2 FPS, 27.0 FPS
1% low, 29.85 / 32.64 ms p95 / p99 and 0.455 ms for the TAA resolve.
The drive and timing data below describe the original Phase 8.2 build.

## Driveway

The local 30 fps recordings cover 27 seconds, including the seat transitions
at 12 and 24 seconds. The 11-second side-by-side uses native centre crops.
On 329 consecutive frame pairs, the fraction of pixels changing by more than
20 grayscale levels fell from 34.48% to 12.34% in a 288 x 96 region above
the gate. After integer block matching on the baseline it fell from 26.69%
to 6.18%. These measurements include real motion, passing poles and JPEG
noise. They are specific to this route. The strongest 1% of two-pixel edges
retained 96% of baseline contrast around the car and 97% in the lower road
region (frames 90 to 309, every fourth frame). No sustained duplicate car
outline was visible in the sampled turns or transitions. A screen-space
check of the centre of the chase view flagged 1,935 of 664,974 high-change
pixels in frames 90 to 329. It checks every third frame where the preceding
baseline pixel falls more than 30 levels outside the current 3x3 range and
the temporal pixel remains outside by over 12 levels in the same direction.
This proxy includes compression and subpixel differences as well as trails.

## Performance

RTX 3060 Laptop, Release x64, Ultra, 1920 x 1080, V-Sync off. Each pair is
before / after. The final column includes motion generation, resolve and
run-to-run variation. The compute timer alone excludes motion generation.

| Route | FPS | 1% low | p95 ms | p99 ms | Resolve ms | Mean frame delta ms |
|---|---:|---:|---:|---:|---:|---:|
| Mountain, dry | 50.6 / 47.8 | 27.3 / 25.6 | 29.69 / 31.17 | 32.66 / 34.39 | 0.457 | +1.16 |
| Mountain, rain | 42.7 / 40.9 | 23.4 / 23.1 | 34.95 / 36.22 | 37.35 / 38.78 | 0.453 | +1.01 |
| Villa tour | 68.4 / 63.9 | 44.4 / 44.7 | 18.59 / 19.81 | 20.34 / 21.83 | 0.470 | +1.02 |

Run the following from the project root. For matched timings repeat the
benchmark with `--no-taa` and a distinct label. Add `--rain` for wet driving
or omit `--mountain` and set `--benchmark 30` for the villa tour.

```powershell
$flags = '--offscreen', '--width', '1920', '--height', '1080', '--novsync'
bin/Release/SmartVilla.exe @flags --mountain --benchmark 60 --label dry
bin/Release/SmartVilla.exe @flags --mountain --record build/before --no-taa
bin/Release/SmartVilla.exe @flags --mountain --record build/after
python tools/measure_taa.py build/before build/after
```
