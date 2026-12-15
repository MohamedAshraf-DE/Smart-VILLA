# Phase 8.3: mountain road polish

Everything north of the estate gate. The villa and its grade are unchanged;
only the J wind key also reaches the estate's plants and lawn.

## Road furniture (world/scripts/build_world_blender.py)

- **Utility poles.** A pole used to stand 1.1 m past the shoulder wherever
  that was. At station 190 it rose out of the top of the retaining wall
  with its base in the air. On cut slopes each pole was seated at a single
  sample, so the downhill side of the base floated. A pole now stands on
  the verge behind whatever edges the road: the U-ditch's outer lip, the
  guardrail or the shoulder. It never stands on a retaining wall or within
  6 m of one, and only where the ground across its footing varies by
  0.45 m or less (0.9 m if the span would otherwise get too long). The
  base sits at the lowest point of the footing, buried 0.5 m, inside a
  concrete collar. Where the left verge is walled, the line crosses the
  road once and continues on the downhill side. Spans whose lowest cable
  came within 4.5 m of rising ground get an extra pole. The lowest
  clearance is now 4.69 m, down from 2.87 m in an intermediate layout
  without that check. Pole positions go to `road_report.json`
  (`utility_poles`).
- **Guardrails.** A run never overlaps a U-ditch on its own side; posts
  used to stand in the channel. Each run ends in a rounded end piece
  (90 degrees away from the road on a 0.45 m radius, with a post at its
  tip) instead of a blunt cut.
- **Collision split.** Guardrails, walls and poles go to
  `road_barriers.bin`, separate from the drivable surfaces in
  `road_collision.bin`.

## Engine

- **Line corridor** (MountainWorld.cpp). Trees within 2.6 m of a span and
  plants inside a pole's footing are not planted (43 instances).
- **Fallen logs and root plates.** Before, these were seated at the lowest
  point of a 1.3-1.4 m footprint and then tilted, so one end dug into the
  slope and the other stood out like a plank. They now rest on the fitted
  plane of the ground. A log lies along the contour, and none is placed on
  ground steeper than about 32 degrees, on uneven ground, or across a hump
  or hollow (49 left out).
- **Jolt.** The barriers are their own static mesh body with friction 0.3
  and restitution 0.12. They used to share the asphalt's 1.0, so a body
  panel scraping a guardrail gripped it and yanked the car round. The
  `paved` wheel classification still uses only the road surface body.
- **Asphalt** (pbr.frag). The procedural crack network drew long straight
  lines across the lanes, because its cell edges were stretched 4.5
  times. It is replaced by a macro layer from Poly Haven's
  `aerial_asphalt_01`, a 30 m scan with real crack sealant, tyre arcs and
  stains, found through BlenderKit (asset
  b03af8df-ff8d-444a-b0f1-e957ec9bc420, CC0). Only its luminance is used,
  in road space. Repair patches are rarer and softer.
- **Far forest.** The billboard cards were tinted blue-grey at half the
  brightness of the mesh needles, and the estate's coastal haze turned
  them pale mint. Cards and needles now share a cedar green, and the
  per-tree variation no longer drifts towards blue. Sky reflection on
  crowns is occluded (x0.35-0.55). Over the mountain the distance fog is
  35 % thinner and bluer (clear weather only). The tone-map grade adds
  22 % saturation and 6 % contrast there, as AgX rolled the sunlit greens
  off towards white.
- **Open valley grass** is a darker, uneven wild green instead of the
  estate's pale dry lawn.
- **Materials.** Guardrails are a weathered white (albedo 0.56, was 0.66
  with a clear coat). Poles are streaked concrete.
- **Wind toggle (J).** Vegetation eases to rest or back into the wind over
  1.5 s. The amount from the previous frame drives the motion vectors, so
  TAA stays consistent while it fades.

## Checks

The key test's J steps on foot and in the car showed the toasts with 0 GL
errors. The 60 s dry mountain benchmark (Ultra, 1920 x 1080, RTX 3060
Laptop) gave 50.30 FPS average and 27.51 FPS 1% low. The previous run
gave 50.06 / 27.50. The autopilot still reaches the plaza.
`deliverables/phase83_before_after.jpg` compares the before and after
views.

```powershell
blender -b world/blender/MRoadGen_SmartVilla_work.blend --factory-startup --python world/scripts/build_world_blender.py
bin/Release/SmartVilla.exe --mountain --offscreen --novsync --width 1920 --height 1080 --benchmark 60 --label p83
$env:SV_DEBUG_VIEW = 1   # development: --look shots of a debug view (1 = base colour)
```
