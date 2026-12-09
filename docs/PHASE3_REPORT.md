# Smart Villa — Phase 3 report: full luxury villa and visual quality

Standalone C++20 · OpenGL 4.5 core · FreeGLUT · built and run from Visual Studio 2026 (x64).
No engine, no Unity runtime. Test machine: NVIDIA GeForce RTX 3060 Laptop GPU (6 GB), 1920 × 1080.

Phase 3 extends the Phase 2 renderer (it was not restarted). The single living room became a
complete two-storey villa on a landscaped plot. Each Phase 2 defect was traced to its root
cause before it was fixed.

---

## 1. The villa

Design source: four reference images that were kept in `ref/` (third-party photographs, used
only as visual reference and not redistributed with the project). These show white cantilevered volumes,
cedar cladding, panoramic glazing, a glass-balustrade balcony, a stepped LED-lit terrace and
mosaic pool, a double-height living room with oak slats and cove LED, a marble fireplace slab,
a floating stair and a glass gallery. Layout and dimensions are in `src/showcase/VillaInternal.h`.

| Level | Spaces (approximate inner size) |
|---|---|
| Ground floor (±0.00, ceiling 3.20) | double-height living room (7.7 × 11.6 m, 6.6 m high) with fireplace wall, oak slats, cove ceiling and a 72-rod chandelier · entrance hall with a pivot door · floating oak stair · kitchen with a waterfall island and tall walnut wall · dining for 8 opening onto the terrace through sliders · garage (6.5 × 7.5 m) with a car and an EV charger |
| First floor (+3.60, ceiling 6.60) | glass gallery over the living room · corridor · master bedroom with a walnut bed wall, a slider to the balcony and an en-suite (freestanding tub, walk-in shower, double vanity) · bedroom 2 with bath 2 · 2.4 m deep cantilevered balcony with a glass balustrade |
| Site (≈ 50 × 75 m) | 24 × 13 m travertine terrace on a 1.2 × 0.6 m paving grid · 12 × 4.8 m pool with LED and steps · lounge, dining and sun-lounger sets · lawn on undulating terrain with a berm · hedged boundary · 20 trees with uplights · entrance court, driveway and bollards |

The structure is generated in C++ from primitives (`ArchKit` on top of `MeshBuilder`):
* walls are built as vertical strips around their openings;
* tile floors are laid on a shared grid, so joints line up across rooms and from inside to the terrace;
* glazing is split by mullions and transoms;
* the stair is built tread by tread with LED nosings and a stepped glass balustrade;
* slabs carry downstands and LED reveals;
* the terrain is a height field with a hole cut where the terrace platform sits.

This gives 50,988 procedural triangles and 1,590 boxes. Every collider and walkable surface comes
from the same calls that create the geometry, so the camera can't walk through walls and
climbs the stair.

**Every object has a purpose and a support.** `tools/blender/validate_layout.py` reads the
exported layout. It tests all 228 placed models against floors, terrain, every procedural box
and each other, and catches four kinds of error:
* floating objects;
* objects sunk into the floor;
* clashes with walls and glazing;
* exact mesh-against-mesh overlaps (Blender BVH).

It found 4 real defects:
* the sectional sofa's plinth was 5 cm above the floor;
* two nightstands cut 20 cm into the 2.6 m king headboard;
* one wall-hung WC stood 3 cm off its wall.

All 4 are fixed, and the final run reports **0 floating, 0 sunk, 0 clashes, 0 overlaps**
(`export/layout_validation.json`, plan `export/layout_plan.png`).

---

## 2. Requirements → implementation

| Requirement | Where / how |
|---|---|
| Multi-level villa: living, kitchen/dining, bedrooms, baths, stair | `VillaArchitecture.cpp`, `VillaInterior.cpp`; section 1 |
| Terrace, pool with water effects, garden, driveway, garage, car | `VillaSite.cpp`. Pool water: refraction of the opaque frame, Beer–Lambert absorption, animated normals, caustics projected on the pool shell, LED pool lights |
| Logical circulation, realistic dimensions | 3.2 / 3.6 / 6.6 m levels, 0.18 × 0.29 m risers, 2.1–2.6 m doors, furniture at catalogue sizes (`authored_report.json`) |
| Architecture from OpenGL primitives, in code | `ArchKit` + `MeshBuilder`; nothing structural is imported |
| Camera navigation, keyboard interaction | first-person with collision and floor/stair/terrain following, orbit, free-fly, 12 viewpoints, Catmull-Rom walkthrough (`Camera.cpp`) |
| Transformations, interactive objects, animation | pivot door (rotation), sliders (translation), curtains (scaling), garage door (rotation + lift), bedroom door. Light-group fades, wind in the foliage, day-phase blends, all driven by Δt (`Animator.cpp`, `VillaScene::update`) |
| Lighting and material demonstrations | 101 lights in 4 groups (12 cast shadows); sun + 4 HDRI skies; PBR with clearcoat, sheen and foliage translucency; F3–F10 feature toggles, debug views, comparison screenshots `c00`–`c08` |
| Procedural geometry | `ArchKit`, chandelier (golden-angle rods), slats, stair, terrain, kitchen and fireplace millwork |
| Auto exposure, HDR tone mapping, interior/exterior balance | histogram metering with per-phase clamps and an EV/s rate limit, AgX + grade (GRAPHICS_MATH §9–10) |
| Day, sunset, blue hour, night; smooth transitions | `VillaScene::settingsFor/apply`: calibrated sky intensity, sun scale, fog, exposure, grade and light groups, blended with smoothstep over 4 s (K key) |
| Interior shadows, contact shadows | spot-shadow atlas (16 × 1024², cached), sun cascades, screen-space contact shadows, SSAO |
| Roughness / reflections, UV and texture scale | per-material roughness calibrated from the measured roughness-map means; world-metre UVs; per-tile hashed UV offset and rotation; box-projected probe reflections + SSR |
| Stability, no flicker | cached shadows with texel snapping, MSAA + alpha-to-coverage foliage, temporally adapted exposure, incremental probe updates |
| Blender use | furniture authoring (27 models), vegetation LODs, layout validation + plan, contact sheets, video encoding: all scripted in `tools/blender/` |
| ≥ 60 FPS at 1080p, quality presets | section 5 |
| Unity HDRP reuse | section 7 |

---

## 3. Phase 2 problems: root causes and fixes

| Symptom | Root cause found | Fix |
|---|---|---|
| Near-white screens, abrupt exposure | Exposure was the mean log luminance of the whole frame (mip chain): the sun disc and bright sky pulled it, and there were no per-scene limits | 128-bin histogram, 40th–95th percentile, per-phase clamps, EV/s rate limit |
| Night too dark, or turning grey-blue | The four sky HDRIs are each normalised for display. Metered, the night sky was as bright as the afternoon, so the meter "corrected" night into dusk | Skies calibrated to one physical scale (1 / 0.22 / 0.025 / 0.009) and blended in log space; lamps keep absolute intensity |
| Debug views mistaken for exposure problems | Debug modes were reachable with a single key during normal use | Debug views (G) only in developer mode (`` ` ``), so they can't be entered by accident |
| Overly reflective surfaces | The roughness maps of Travertine009 and Marble012 are polished scans (measured means 0.037 and 0.066), so floors rendered as mirrors | Roughness map means measured in Blender; each factor set to a target (floors 0.36, honed paving 0.62, polished marble ≈ 0.21, oiled parquet ≈ 0.5) |
| Black ground-floor rooms (new in Phase 3) | 9 of 11 probes were entirely NaN: `pow(1 − u, 5)` with u slightly > 1 by rounding; one NaN pixel spreads through the convolution and the next bounce | All Fresnel bases clamped; probe validation logged at start-up (GRAPHICS_MATH §13) |
| Orange interiors at night | `kelvinToRGB(2900 K)` ≈ (1, 0.45, 0.17), the colour an uncorrected camera records | Lamp colours white-balanced to 3400 K (von Kries, GRAPHICS_MATH §11) |
| Misaligned exterior flooring | Floor areas were tiled independently, without a shared grid | One paving grid (origin x −8.4, z 6.0, 1.2 × 0.6 m) shared by terrace, steps, pool coping and interior thresholds; pool and terrace dimensions are multiples of it |
| Isolated, arbitrary plant | Plants were placed one by one, with no composition rule | Planting is designed as structure: hedges frame the terrace and boundary, topiary marks the entrance, troughs line the balcony, and trees form groves along the edges and balance the views. Every plant sits in soil or a planter (validated) |
| Interior lighting without depth | Unshadowed local lights only; ambient from the sky IBL | 12 shadowed key spots, cove LED, washers on slats and stone, 11 room probes with 3 bounces |
| Empty exterior | One terrace | Complete site, section 1 |
| Furniture that didn't look designed | Unrelated downloads at varying quality and scale | 27 pieces authored to one design language and real dimensions; downloads kept for decor and vegetation |
| Wrong viewpoints | Hand-entered yaw angles | Viewpoints defined by eye + target (GRAPHICS_MATH §14) |

---

## 4. Screenshots and video

All images are real-time OpenGL frames captured by the program (`--capture`, 1920 × 1080) in
`screenshots/phase3/`:
* `day_00`–`day_11`: 12 viewpoints;
* `sunset_*`, `bluehour_*`, `night_*`: the same viewpoints in the other three phases;
* `int_*`: doors open, garage open, curtains closed;
* `c00`–`c08`: feature on/off comparisons;
* `debug_*`: debug views.

Sheets and video in `deliverables/`:

| File | Contents |
|---|---|
| `phase2_vs_phase3.png` | Phase 2 (left) vs Phase 3 (right): living room day, garden day, blue hour, night |
| `day_exterior_interior.png` | the 12 day views (exterior and interior) |
| `sunset.png`, `bluehour_night.png` | evening phases |
| `features_and_debug.png` | feature comparisons, debug views, interactive states |
| `walkthrough_day_to_night_1080p.mp4` | 80 s cinematic walkthrough at 1080p30, recorded frame-exact from the program (`--record`). Route: driveway → entrance → living room → stair → bedroom → balcony → terrace → garden → aerial. The light moves from afternoon to night along the way |

Phase 2 screenshots are kept separately in `screenshots/phase2/`.

---

## 5. Performance (RTX 3060 Laptop, 1920 × 1080 fullscreen, V-Sync off)

Method: the 80 s cinematic walkthrough (interior and exterior, doors opening), 3 s warm-up
excluded, about 10,000 frames per run. Raw data: `benchmark/benchmark_1920x1080_final_<preset>.json`
and `_frames.csv`.

| Preset | Avg FPS | 1% low FPS | p95 / p99 / max frame | Features |
|---|---|---|---|---|
| Low | 224.7 | 114.4 | 5.9 / 7.0 / 13.2 ms | no MSAA, SSAO, SSR or spot shadows; LOD bias 0.7 |
| Medium | 160.8 | 79.7 | 8.3 / 10.8 / 15.9 ms | + 4× MSAA, SSAO, contact and spot shadows (LOD bias 0.7) |
| **High** (default) | **129.7** | **61.0** | 11.5 / 14.8 / 23.0 ms | + SSR, LOD bias 1.0, 3 probe faces per frame |
| Ultra | 110.8 | 52.0 | 13.6 / 17.8 / 29.6 ms | + LOD bias 1.5, 6 probe faces per frame |

High at a glance:

| Measure | Value |
|---|---|
| GPU time | 7.6 ms per frame (main pass 5.0, prepass + SSAO 1.9, shadows 0.14, bloom/exposure/tone map 0.4) |
| Draw calls | 478 (instanced) |
| Triangles submitted per frame | 5.9 M, all passes |
| Process | RAM 1.8 GB, CPU 1.5 % |
| VRAM | 1.45 GB of 6 GB |
| Start-up | 5.9 s |
| Errors | 0 GL errors, 0 logged errors |

Phase 2 by comparison: one room, 141.9 FPS average, 78.1 FPS 1% low.

Optimisations made in Phase 3, each measured:

| Change | Effect |
|---|---|
| Depth pre-pass into the MSAA target, LEQUAL shading (GRAPHICS_MATH §12) | Main pass in the garden view: 15.8 → 8.6 ms; walkthrough average 77 → 108 FPS |
| VRAM query throttled to once per 10 s | Removed an 8 ms driver sync that hit once per second (1% low 45 → 50 FPS) |
| Tree LOD bands {11, 28} m, hedge LOD bands {6, 22} m | Hedge LOD0 is 125k triangles of alpha-tested leaf cards; 1% low 50 → 61 FPS |
| Cached shadows, instancing, clustered culling | Shadows cost 0.14 ms on average because they re-render only when something moves |

---

## 6. Improvements and limitations

**Improved since Phase 2:** the whole building and site; calibrated exposure across four day
phases with smooth transitions; shadowed interior lights; multi-bounce room probes; realistic
roughness; white-balanced lamps; authored furniture; validated placement; and performance with
more than twice the triangles (2.29 M vs 1.04 M) and nearly 7 times the lights (101 vs 15).

**Limitations (honest list):**
* Indirect light comes from 11 box probes, not real-time GI. Small rooms with one window (the
  master bath by day) stay darker than a photograph would show, and light doesn't bleed
  through a doorway beyond the probe boxes.
* Only 12 of 101 lights cast shadows (atlas budget). The rest are wall washers, LED strips and
  garden lights, where the missing shadows are rarely visible.
* Foliage has no shadow LODs or impostors. Very distant trees still use 20–30k-triangle LOD2.
* The night sky HDRI has no moon disc; moonlight is the sky's ambient only.
* Ultra misses the 60 FPS 1% low on this laptop GPU. It is intended for stills and the
  recorded video.
* The plain plaster walls in the bedrooms and corridor have no artwork, so these rooms read
  emptier than the living areas.
* `LivingRoomScene.cpp` (Phase 2) is still compiled as a reference but isn't loaded.

---

## 7. Reuse in Unity HDRP

* `export/villa_layout.json`, written at every start, lists:
  * every placed model: file, category, position, yaw, scale and world bounds;
  * 101 lights: type, position, direction, linear colour, intensity, range, cone angle and shadow flag;
  * 11 probe volumes with capture points;
  * walkable surfaces, colliders and all 1,590 procedural boxes;
  * a 1 m terrain height grid;
  * the 12 viewpoints.
* `assets/models/authored/*.glb` (27 pieces + hedge LODs) and `assets/models/*_lod/` import
  directly. Materials are named `SV_*` for remapping to HDRP Lit.
* Coordinates are in metres, Y up. Unity is left-handed: negate Z for positions and directions,
  and negate yaw.
* Licences and attributions travel with the assets (`docs/ASSETS.md`, `assets/asset_manifest.json`).

---

## 8. How to reproduce

See `README.md`, sections 2 and 4. In short:
1. Open `SmartVilla.sln`, select Release | x64 and build.
2. Run `bin\Release\SmartVilla.exe` (`--capture`, `--benchmark`, `--record`, `--quality` for the
   automated modes).
3. Run `blender -b --factory-startup --python tools/blender/validate_layout.py -- .` to check the layout.
