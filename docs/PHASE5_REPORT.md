# Phase 5: Interactive Smart Villa, Coastal Estate and Drivable Car

Phase 5 builds on the Phase 4 checkpoint (tag `phase4`, commit `2c2453d`, kept unchanged). The
engine is still the project's own C++20 / OpenGL 4.5 core / FreeGLUT renderer, built with the
Visual Studio solution. No Unity, no other engine, no CUDA, OptiX or proprietary GPU
dependency, no driver change and no NVIDIA SDK were introduced.

Three open-source libraries were added, all built from source (section 2): **Jolt Physics** for
walking, doors and the car, **meshoptimizer** for mesh optimisation and far LODs, and
**FastNoise2** for the coastal landscape.

## 1. Results at a glance

| Area | Phase 4 | Phase 5 |
|---|---|---|
| Collision | Camera against static boxes; doors were animation only, so the player could walk through a closed door | Jolt `CharacterVirtual` walker against a static compound (440 boxes), 2 terrain height fields and 22 kinematic door / slider / gate bodies that follow their animation. A closed door blocks the player |
| Interaction | Hotkeys 1–6, T, L, O, P, F | 45 interactives. Each has a look-at prompt ("[E] Open Bedroom door"), and all appear in a Smart Home panel (**U**) grouped by room |
| Kitchen and baths | Static fronts | Opening fridge (both doors, interior light, glass shelves, contents), pantry, 4 drawers, oven (interior glow), induction hob (glowing zones), kitchen tap and 2 rain showers with running water and sound |
| Car | Parked model | Drivable Mercedes-AMG GT 63: Jolt `VehicleConstraint`, AWD, automatic gearbox, suspension, speed-sensitive steering, chase and driver's-seat cameras, head and brake lamps, engine sound. You get in and out at the driver's door |
| Estate | Lawn plot | Continuous hedge boundary with render walls, a sliding vehicle gate (remote **R**) and a pedestrian gate |
| Surroundings | Ground plane and HDRI | FastNoise2 coastal landscape in 4 LOD rings to the horizon, coastline, beach, animated sea with sun glint, distant hills and villas, haze |
| Road | none | 297 m loop road, 7 m wide (122 sections), kerbs, lane markings and shadowed street lights. Joined to the estate by the driveway |
| Roof | Plain roof slab | Roof terrace reached by a second stair flight: pergola lounge, bar, dining for six, loungers, planters, glass balustrade, its own light circuit |
| Start-up | Black window for about 8 s | Loading screen with a progress bar and stage names; the window never shows "Not Responding" |
| Shadows | Re-rendered when anything moved | Static/dynamic shadow cache: a moving car re-renders only itself (section 8) |

**Images and videos** (all real-time engine output, no generated imagery):

| File | Contents |
|---|---|
| `deliverables/phase5_showcase.png` | Interior (kitchen, hob, shower), exterior (gates, car, estate at night), rooftop (dining, lounge and bar, blue hour), coast |
| `deliverables/phase5_controls_keytest.png` | Frames from the scripted controls check (section 9) |
| `deliverables/phase4_vs_phase5_exterior.png` | Garden, car (day and night) and pool at night, same camera, Phase 4 left and Phase 5 right |
| `deliverables/phase4_vs_phase5_interior.png` | Kitchen, fireplace, master bedroom and bath, same camera |
| `deliverables/phase5_walkthrough_day_to_bluehour_1080p.mp4` | 110 s cinematic walkthrough at 1080p30: the house, then the roof terrace at sunset, then the road and coast at blue hour |
| `deliverables/phase5_driving_demo_sunset_1080p.mp4` | 48 s driving demo at 1080p30: in the car, the gate opens by remote, down the driveway, about one and a half laps of the loop road |

The videos are recorded frame-exact with `--record` and encoded with Blender's FFmpeg
(`tools/blender/encode_video.py`); `*.mp4` is git-ignored. Single frames are in
`screenshots/phase4/` (`p5_*`, `p5cmp_*`, `keytest/k3*`, `keytest/k4*`, `keytest/k50*`) and
`screenshots/p5_loading.png`. The sheets are rebuilt by `tools/make_phase5_sheets.py` and
`tools/make_phase5_comparison.py`.

## 2. Libraries and architectural decisions

| Library | Version | Licence | Use |
|---|---|---|---|
| Jolt Physics | 5.7.0 | MIT | Character, doors, gates, car |
| meshoptimizer | 1.3 | MIT | Vertex-cache / overdraw / fetch optimisation of every imported mesh; far-LOD simplification |
| FastNoise2 | 1.1.1 (pinned) | MIT | OpenSimplex2 fBm landscape height, through its C API |
| Effekseer | evaluated | MIT | **Not integrated**: water, hob and oven effects are simple procedural meshes and emissive materials, so a particle runtime would add a second renderer for no visible gain |
| Material Maker | evaluated | MIT | **Not needed**: every surface already uses scanned PBR sets |

Jolt and meshoptimizer come from vcpkg (built from source). FastNoise2 is not in vcpkg: it is
built from the pinned tag by `tools/build_fastnoise2.sh` into `third_party/FastNoise2`. Licence
texts are in `third_party/licenses/`. No prebuilt binary from elsewhere is used.

**Decisions:**

* **Physics behind one interface.** `src/physics/PhysicsWorld` hides Jolt behind a pimpl. The
  rest of the program sees boxes, height fields, kinematic bodies, a character and a vehicle in
  GLM types, so Jolt headers compile in one file and the renderer stays independent of it.
* **Static world as one compound.** The 440 collider boxes the scene already had become one
  static compound shape, and the terrain becomes two height fields (estate and landscape). The
  broad phase then holds a handful of bodies instead of hundreds.
* **Doors are kinematic bodies.** Each door, slider and gate leaf is a kinematic Jolt body moved
  to its animated pose every frame (`MoveKinematic`), so the character is pushed or stopped
  physically. The animation remains the source of truth. Furniture fronts (fridge, pantry,
  drawers) are kinematic too but are excluded from the doorway audit (section 3).
* **The walker is a `CharacterVirtual`.** It handles stairs (step-up), slopes and sliding along
  walls the way Jolt's character sample does; the camera eye rides on it.
* **The car is a `VehicleConstraint`**, and its pose is copied onto the imported model's own
  node hierarchy (GRAPHICS_MATH section 20), so the asset is used unmodified.
* **FastNoise2 through its C API.** The C++ node API needs FastSIMD's headers; the C API
  (`fnNewFromMetadata`, `fnGenUniformGrid2D`) does not, so only `include/` is vendored.
* **meshoptimizer at load time.** Far LODs are derived when a model is loaded (`#far` suffix in
  the scene description) rather than stored, so no derived meshes need distributing
  (GRAPHICS_MATH section 22).

## 3. Doors and collision

Every door in the villa was audited. Each one has a leaf, an animation, a kinematic body, a
prompt and a Smart Home panel entry:

| Where | Doors and sliders |
|---|---|
| House | Entrance pivot door, dining sliders (west, east), garage door, gallery terrace door, gallery balcony door, master bedroom door, master balcony slider, master bath door, bedroom 2 door, bedroom 2 balcony slider, bath 2 door |
| Roof | Roof terrace door at the head of the second stair flight |
| Estate | Sliding vehicle gate, pedestrian gate |

These 15 leaves and the 7 furniture fronts (fridge doors, pantry, drawers) are the 22
kinematic bodies of the physics world.

**Collision rules:**

* A closed leaf blocks the character.
* An opening leaf pushes it.
* An open doorway is clear.

**Doorway audit.** At start-up, `VillaScene` checks every door's passage: 0.8 m each side of
the leaf line, knee to head height. Any collider standing in it is logged as a warning. Phase 4
had furniture and a wall panel standing in door passages; the final build logs none.

**Verification.** The scripted check walks the player into the closed master-bedroom door
(blocked), presses E, and walks through (frames `k30`–`k33`).

## 4. Smart home

Looking at an operable object shows a prompt naming the key and the action ("[E] Open
Bedroom door", "[E] Turn on Kitchen tap"). **E** or a left click performs it. **U** opens the
Smart Home panel, which lists all 45 interactives by room with their state; arrows select,
Enter or a click toggles.

| Room | Items |
|---|---|
| Entrance hall | Entrance door, lights |
| Living room | TV, fireplace, lights |
| Kitchen | Fridge (both doors), pantry, oven, hob, tap, lights; 4 drawers (prompt only, not in the panel) |
| Dining | Two sliders, lights |
| Garage | Garage door, lights |
| Gallery and corridor | Terrace door, balcony door, lights |
| Master bedroom | Door, balcony slider, curtains (left and right), lights |
| Master bath | Door, rain shower, lights |
| Bedroom 2 | Door, balcony slider, lights |
| Bath 2 | Door, shower, lights |
| Rooftop | Roof door, lights |
| Garden and pool | Facade and garden lights, pool lights |
| Estate | Main gate, pedestrian gate, driveway and street lights |

**Behaviour:**

* **Lights.** Each room circuit fades its lamp group in and out: its emissive fittings and
  local lights.
* **Fridge.** Opening it switches on its interior light and lighting group.
* **Oven and hob.** These light the oven window and the induction zones.
* **Water.** Tap and showers show animated streams of jets (GRAPHICS_MATH section 25) with
  water sound that fades with distance (inverse square over 8 m).
* **Doors.** Doors and drawers play open and close sounds (WinMM, no extra library).

## 5. The car and the full route

The Mercedes-AMG GT 63 from Phase 4 is now a Jolt vehicle:

* 2,045 kg, all-wheel drive, 900 Nm, automatic gearbox, four independent suspensions,
  wheels of r = 0.37 m.
* Steering is speed-sensitive: the lock and the rate both fall with speed.
* S brakes first and selects reverse only near standstill.
* A parked car holds its hand brake and is put to sleep after 20 frames at rest, so it does
  not creep.

**The full route works end to end** (`--keytest` frames `k40`–`k50`, and the driving demo):

1. Walk to the driver's door. The prompt reads "[E] Get in Mercedes-AMG GT 63".
2. **E**: you are in the driver's seat; the chase camera follows.
3. **R**: the remote opens the main gate. While driving, the gate counts as the nearest remote
   target within 45 m.
4. **W**: drive down the driveway, through the gate and onto the loop road. **A / D** steer,
   **Space** is the hand brake, **C** switches to the driver's-seat view, **L** toggles the
   lights.
5. Drive the loop, return, stop. **E**: get out beside the driver's door.

**Wheel fix found in this phase.** The close-up renders (`p5_wheel_*`) showed the right-hand
wheels turned 180°: the inside of the rim faced out, with the calliper showing through. The
wheel transform from Jolt was requested with the wrong "right" axis. This car's wheels are all
authored in place (the left ones already mirrored), so all four take the car's right (model
−X). All four wheels now show their spokes, and spin matches travel.

## 6. Boundary, coast and road

* **Boundary.**
  * A continuous hedge boundary surrounds the estate.
  * The vehicle gate is a bronze frame with vertical slats that slides west behind the wall.
  * A pedestrian gate sits beside it.
  * Both gates are kinematic bodies.
* **Landscape.**
  * `worldHeight(x, z)` blends the estate terraces into a FastNoise2 landscape that rises
    inland into hills and falls to a beach and the sea floor (GRAPHICS_MATH section 21).
  * It is meshed in four rings: 1.2 m near the estate, then 4, 24 and 120 m to the horizon.
    That is 148 patches and 265k triangles.
  * Skirts hide the cracks where rings meet.
  * Physics uses the same function through two height fields.
* **Coast.**
  * The coastline is a sum of sines, about 118 m south of the house.
  * The sea is an animated plane at −18 m with wave normals, Fresnel, sky reflection and sun
    glint (GRAPHICS_MATH section 24).
  * Distance haze hides the edge of the world.
* **Road.**
  * The loop is a rounded rectangle (half-extents 31.5 × 48 m, corner radius 12 m) around the
    estate. It is extruded along its centre line with asphalt, kerbs and lane markings.
  * It descends 4 m towards the sea.
  * The terrain is pulled to the road through a signed-distance blend.
  * Street lights are spot lights on their own circuit.

## 7. Roof terrace

A second stair flight rises from the gallery to the roof door (sawtooth stringer, glass
balustrade). The terrace holds:

* a cedar pergola with LED strips and two spots over an outdoor sofa, armchairs and a coffee
  table;
* a bronze bar with walnut shelves, three stools and its own light;
* three sun loungers with side tables;
* a dining table for six under two bronze lanterns;
* planters, topiaries, and deck LEDs every 3 m.

It is furnished from the authored outdoor set and switched as the "Rooftop" circuit. The
fine shadow cascade was raised to 10.8 m to cover the roof.

## 8. Rendering polish and fixes

| Change | Detail |
|---|---|
| Shadow cache | Sun cascades and spot tiles keep a *static* depth map, rendered only when a static caster changes. Each frame the static map is copied and the *dynamic* casters (the car) are drawn on top. A tile or cascade the car never touches is not re-rendered. Shadow GPU time while driving fell from 2.9 ms to 1.2 ms (GRAPHICS_MATH section 23) |
| Far LODs | Trees, shrubs and boulders get a third LOD simplified at load time by meshoptimizer, for example olive LOD 2: 18,814 → 2,643 triangles |
| Coarse cascade coverage | The site cascade now spans the whole loop road (y −5…16, z −53…57). Before this, ground lower than y −2 where the road dips to the coast lay outside the cascade's depth range and read as shadowed. That showed as a dark band, or striped shadow acne at sunset, across the road |
| Foliage | Opaque materials with an albedo map on vegetation are switched to alpha-masked, double-sided. The boundary birches, whose leaf texture has no alpha channel, were replaced by Tree Small 02 |
| Terrain skirts | Only on patch edges at a ring's outer boundary. Patches inside a ring share their edge vertices exactly |
| Car wheels | See section 5 |

## 9. Stability and verification

* **Loading screen.** The scene builds inside the GLUT main thread. Every stage reports
  progress through `core/Progress.h`: materials, architecture, interior, garden / coast /
  road, roof terrace, sky, physics. The handler redraws the loading screen and pumps the
  window's messages at most every 50 ms. Windows never marks the window "Not Responding", and
  the first frame is the finished scene. Start-up is about 8.3 s in Release.
* **Keyboard layouts.** The window procedure reads each key's Windows virtual-key code rather
  than the typed character. A key has the same code on the English and Arabic layouts, so W
  still walks when the layout is Arabic, where it types an Arabic letter. A key-up is matched to
  its key-down, so a layout switch while a key is held can't leave it stuck.
* **Release.** `--keytest` runs the scripted check with no warnings or errors. It covers the
  door audit walk, the Smart Home panel, getting in, the gate remote, driving, braking, the
  camera views, steering and getting out. The 1080p benchmarks report 0 GL errors and 0 logged
  errors.
* **Debug.** The Debug build (KHR_debug context, `JPH_DEBUG`) builds without warnings and
  renders the scene with no assertion and no GL error. The context logs only NVIDIA
  informational notices (MSAA fallback on scissored clears, buffer placement hints). The full
  keytest is too slow in Debug for the 15-minute limit: unoptimised Assimp takes about a
  minute to parse 2.9 M imported triangles. Before the limit it had reached the master-bedroom
  walk-through with no errors.
* **Headless checks used during the phase:**
  * `--look` renders fixed cameras, with a sixth field to open interactives.
  * `--benchmark N [--drive]` runs a 60 s measured tour or autopilot drive.
  * `--record DIR [--drive]` records frame-exact video frames.
  * No OS-level input injection is used.

## 10. Performance

Measured on the RTX 3060 Laptop GPU (6 GB), 1920 × 1080 window (1920 × 1055 client area), V-Sync
off, 60 s per run, final build. *Tour* = the cinematic walkthrough through the house and
garden (`--benchmark 60`); *drive* = the car on autopilot from the garage through the gate and
round the loop road, gate open and lamps on (`--benchmark 60 --drive`). JSON and per-frame CSV
files are in `benchmark/` (`*_p5final_*`).

| | Phase 4 tour High | **Phase 5 tour High** | **Phase 5 drive High** | Phase 5 drive Medium | Phase 5 drive Ultra |
|---|---|---|---|---|---|
| Average FPS | 110.3 | **93.3** | **93.7** | 114.7 | 82.2 |
| 1 % low FPS | 50.5 | 49.4 | 46.5 | 58.8 | 42.8 |
| p50 / p95 / p99 frame | 8.6 / 12.7 / 16.7 ms | 10.5 / 13.6 / 16.9 ms | 9.9 / 15.7 / 18.6 ms | 8.2 / 12.8 / 15.8 ms | 11.5 / 18.1 / 21.0 ms |
| Frames over 16.7 ms | n/a | 1.2 % | 3.0 % | n/a | n/a |
| GPU time (avg) | 8.9 ms | 10.6 ms | 10.5 ms | 8.2 ms | 12.0 ms |
| of which shadows | 0.13 ms | 0.12 ms | 1.20 ms | 0.92 ms | 1.71 ms |
| Draw calls | 310 | 578 | 580 | 589 | 514 |
| Process RAM / VRAM (all processes) | 2.30 / 1.73 GB | 2.46 / 1.87 GB | 2.49 / 1.87 GB | 2.50 / 1.87 GB | n/a |
| Start-up (to first frame) | 7.0 s | 9.0 s | 7.7 s | 9.4 s | 7.3 s |
| GL errors / logged errors | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |

The Phase 4 column is the Phase 4 build re-measured under the same conditions. Ultra tour,
measured before the last two fixes of section 8: 81.5 FPS average, 44.8 1 % low.

**Reading the numbers.**

* **High holds 60 FPS while exploring and driving.** It averages about 93 FPS in both. 98.8 %
  of tour frames and 97 % of driving frames take under 16.7 ms, and p95 stays under 16 ms.
* **The 1 % low is below 60 on High** (46–49 FPS), as it already was in Phase 4 (50.5).
  * The slow frames are isolated spikes, not sustained drops.
  * On the tour most fall in the first frames, when the tour opens the doors on its path and
    the room light probes are re-captured.
  * While driving they cluster in a few stretches of the lap. The likely cause is the
    street-light shadow tiles re-rendered as the car passes them.
  * Medium brings the 1 % low to 58.8 FPS.
* **What Phase 5 costs.** Against Phase 4 the frame cost rises by about 1.7 ms of GPU time.
  That pays for the landscape to the horizon, the sea, the road, the roof terrace, the
  boundary and their lights.
* **Shadow cache.** Without it, a moving car invalidated every cascade and spot tile it
  crossed: 2.9 ms of shadow work per frame while driving. With it, the driving cost is 1.2 ms.
  It still covers the car's own shadow and the street-light tiles it passes, now over a site
  cascade enlarged to the whole loop.

## 11. Requirements map

**University requirements:**

| Requirement | Where / how |
|---|---|
| Multi-level villa: living, kitchen / dining, bedrooms, baths, stair | `VillaArchitecture.cpp`, `VillaInterior.cpp`; Phase 5 adds the roof terrace and its stair (section 7) |
| Terrace, pool with water effects, garden, driveway, garage, car | `VillaSite.cpp`; pool water (Phase 4); car now drivable (section 5) |
| Logical circulation, realistic dimensions | 3.2 / 3.6 / 6.6 / 7.06 m levels, 0.18–0.19 m risers, doorway audit (section 3) |
| Architecture from OpenGL primitives, in code | `ArchKit` + `MeshBuilder`; boundary, gates, road, terrain and coast are also generated in code |
| Camera navigation, keyboard interaction | First person on a Jolt character, orbit, free fly, 12 viewpoints, Catmull-Rom walkthrough, chase and driver's-seat car cameras |
| Transformations, interactive objects, animation | Rotation (doors, fridge, wheels and steering), translation (sliders, drawers, gates), scaling (curtains, water streams); all driven by Δt; transform table in GRAPHICS_MATH section 25 |
| Lighting and material demonstrations | 137 lights in room circuits; sun + 4 HDRI skies; PBR with clear coat, transmission, sheen; per-room switching in the Smart Home panel |
| Procedural geometry | Architecture, terrain (FastNoise2 height field in LOD rings), road extrusion along a rounded-rectangle centre line, water jets, pergola |
| Shadows, reflections, exposure, tone mapping | Cascaded PCSS sun shadows with a static/dynamic cache, spot-shadow atlas, contact shadows, SSAO, SSR + probes, histogram auto exposure, AgX |
| Day, sunset, blue hour, night with smooth transitions | K key; the walkthrough runs day → sunset → blue hour |
| Stability, no flicker | Loading screen, texel-snapped cached shadows, MSAA + alpha-to-coverage, verified Debug and Release |
| ≥ 60 FPS at 1080p, quality presets | Section 10 |
| Documentation of the mathematics | `docs/GRAPHICS_MATH.md`, sections 1–26; Phase 5: 20–26 |

**Phase 5 brief:**

| Brief item | Where / how |
|---|---|
| Preserve Phase 4; keep the C++ / OpenGL 4.5 / FreeGLUT / VS stack | Tag `phase4` untouched; same solution and renderer |
| Rendering polish | Section 8; comparison sheets |
| Doors and collision | Section 3 |
| Smart home interactivity, prompts, panel | Section 4 |
| Boundary, vehicle gate, pedestrian gate | Section 6 |
| Coastal environment: sea, coastline, haze | Section 6 |
| Road network | Section 6 |
| Drivable Mercedes and the full route | Section 5 |
| Rooftop terrace | Section 7 |
| Asset-first sourcing with licensing | `docs/ASSETS.md` (Phase 5 asset use) and section 12 |
| Debug and Release, loading screen, Arabic and English layouts | Section 9 |
| High ≥ 60 FPS while exploring and driving | Section 10 |
| Controls guide | `README.md` section 3, and **H** in the program |
| Screenshots, walkthrough, driving demo, comparisons | Section 1 |
| Jolt, meshoptimizer, FastNoise2; Effekseer and Material Maker evaluated | Section 2 |

## 12. Licensing

* **No new asset downloads in Phase 5.**
  * The roof terrace uses the authored outdoor furniture set and existing downloads.
  * The road reuses Poly Haven *Clean Pebbles* (CC0), tinted to asphalt.
  * The landscape reuses the existing grass, rock and sand scans.
  * The birch trees were replaced by an existing CC0 tree.
* **Libraries.** Jolt, meshoptimizer, FastNoise2 and FastSIMD are MIT; the licence texts are in
  `third_party/licenses/`, and attribution for all assets remains in `docs/ASSETS.md`.
* **Compliance.** Nothing was purchased, no authentication or download restriction was
  bypassed, and no untrusted precompiled binary was run.

## 13. Limitations

* **Sea.** The ripple pattern is regular when seen at a grazing angle from far away (a sum of
  directional waves, no FFT ocean).
* **Car interior.** It is the asset's simplified cabin: fine from the driver's seat, but not
  detailed.
* **Water.** Tap and shower streams are animated geometry, with no splashes or wet surfaces.
* **Traffic.** Only the player's car is on the road.
* **Debug keytest.** Too slow to finish in the time limit (section 9); Release runs it in full.
* **Frame-time spikes.** On High the 1 % low is 46–49 FPS (section 10). Ultra averages 82 FPS, but its p95 is above 16.7 ms, so it is meant for stills.

## 14. How to run

* Open `SmartVilla.sln`, select **Release | x64** and press Ctrl+F5, or start
  `bin\Release\SmartVilla.exe`.
* The program starts in first person on the lawn. **H** shows the controls and **U** the Smart
  Home panel. To drive, walk to the car on the driveway, press **E** and then **R**.

```
SmartVilla.exe --keytest                                          # scripted controls check
SmartVilla.exe --width 1920 --height 1080 --quality high --benchmark 60 --label tour
SmartVilla.exe --width 1920 --height 1080 --quality high --benchmark 60 --drive --label drive
SmartVilla.exe --look "15.6,0.7,-13.4;13.9,0.4,-12.3;45;day;wheel_fr"
SmartVilla.exe --look "18.5,1.5,-16.5;13.25,0.6,-10.6;50;night;car_garage;garage"   # 6th field opens interactives
SmartVilla.exe --width 1920 --height 1080 --record DIR [--drive]  # walkthrough / driving demo frames
```
