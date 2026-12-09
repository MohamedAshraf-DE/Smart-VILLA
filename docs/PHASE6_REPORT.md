# Phase 6: Final Professional Polish, Photorealism and Physical Realism

Phase 6 polishes Phase 5; it is not a redesign. The architecture, layout, coast, road, roof
terrace, pool, interiors, car, smart-home features, cameras and the custom OpenGL 4.5 /
FreeGLUT renderer are unchanged. Every change was judged against Phase 5 from identical
cameras, and changes that looked worse were reverted.

* Baseline: tag `phase5` (commit `c57fdf0`). Recoverable exe and screenshots are in `checkpoints/phase5/`.
* Branch: `phase6-final-polish`. Final commit tagged `phase6`; **nothing has been pushed**.
* Test machine: RTX 3060 Laptop GPU (6 GB), 1920 × 1080 (1920 × 1055 client area), V-Sync off.

## 1. Results at a glance

| Area | Phase 5 | Phase 6 |
|---|---|---|
| Lawn | Texture plus 5,639 clump meshes that shrank away at 5–8.5 m: a visible circle of grass around the camera | Procedural blades (576/m², 3 LODs, 1/d² density): no circle, wind gusts, bending under feet and wheels, mowing stripes |
| Car judder | 28.7 mm RMS frame-to-frame (60 Hz physics at 90 fps) | 0.42 mm RMS (render interpolation) |
| Gearbox | Jolt automatic: dropped to neutral when coasting, rpm sat at idle under braking | 9-speed MCT-style shifting, launch slip, traction control, rev-matched braking |
| Engine sound | Synthesised | Granular resynthesis from 887 recorded V8 engine cycles (on load, off load, in-cabin), shifts, overrun, tyres and road from the Jolt telemetry (hotfix, section 13) |
| Garage door | Swung into the bay and could lift or drag the car | Retracts under the ceiling; safety edge stops and reopens it on the car (0.0 mm car movement) |
| Living-room TV | Did not switch on from its own prompt | Fixed |
| Bath | No tub filler or drain | Floor-standing filler and a brushed-metal slotted drain (authored) |
| Placement | Floating book stack, towels in the air | On their supports; whole-layout support audit |
| Marble | Roughness ≈ 0.21, read as wet plastic | Honed: kitchen ≈ 0.33, bath ≈ 0.32 |
| Driveway | Blotchy macro variation | Even brushed concrete |
| Shadow cache | — | Fixed a Phase 6 regression: a parked car re-rendered a cascade every frame |
| Tour, High | 93.3 fps (1 % low 49.4) | 91.2 fps (1 % low 50.7) |
| Drive, High | 93.7 fps (1 % low 46.5) | 91.2 fps (1 % low 48.8) |

Deliverables (in `deliverables/`):

| File | Contents |
|---|---|
| `phase5_vs_phase6_exterior.png` | garden, lawn, pool, car, blue hour: Phase 5 vs Phase 6 from identical cameras (High) |
| `phase5_vs_phase6_interior.png` | living room, kitchen, bath, bedroom, sunset living room |
| `phase5_vs_phase6_grass_closeups.png` | centre crops of the lawn at three distances |
| `phase5_vs_phase6_material_closeups.png` | marble, bath, driveway, floor and roof crops |
| `phase6_ultra_showcase.png` | Ultra: garden, pool at night, car at night, living room, bath, blue hour |
| `phase6_walkthrough_1080p.mp4` | cinematic walkthrough, day to blue hour |
| `phase6_driving_demo_amg_audio_1080p.mp4` | driving demo at sunset **with the new engine audio** |
| `phase6_garage_demo_1080p.mp4` | drive in, park, close, reopen, close onto the car (safety stop), reverse out |

The individual shots are in `screenshots/phase4/` (`b5_*` = Phase 5 exe, `p6_*` = Phase 6 High,
`p6u_*` = Phase 6 Ultra), rendered by `tools/render_compare_views.sh` with the same 16 cameras.

## 2. Lawn grass (GPU Gems 1 ch. 7)

The brief asked for:
- better blades and density, with height and colour variation;
- translucency;
- wind of varying strength;
- smooth LOD with no visible circle;
- bending by the player and the car;
- a maintained lawn look, with instancing and culling.

**How it was built.**
- One 2 × 2 m tile of 2,304 blades is instanced over each 2 m cell that holds turf (222 tiles),
  with random 90° rotations so the pattern doesn't repeat.
- The vertex shader builds each blade from its root, height, width, facing and a random `r`:
  - the root is planted at the ground height read from a 0.1 m turf / height map, so blades
    follow the terrain and stop at paths, beds and paving;
  - the blade bends as a circular arc, keeping its length;
  - the width tapers toward the tip;
  - the normal is rounded across the blade.
- Lean is the sum of:
  - a rest splay;
  - the mowing direction of the blade's stripe;
  - gusts (value noise scrolling across the lawn) and flutter;
  - benders: the walker's feet and the car's two axles.
- **Density:** a blade is kept while `r < (7 m / d)²`, which holds the number of blades per
  pixel about constant. Blades shrink smoothly at their threshold and widen as they thin, so
  nothing pops and there is no circle.
  - Three LOD meshes (all blades, the half with `r < 0.5`, the fifth with `r < 0.2`) are
    prefixes of the tile, chosen so that a coarser level never lacks a blade the shader would draw.
- **Maintained look:** alternating 1.1 m mowing bands lean ±z, so blades show lit or shaded
  faces depending on the view. The same view-dependent shade is applied to the ground texture
  beyond the blades, so the stripes run to the hedges.
- **Colour:**
  - root-to-tip gradient, slightly drier tips, ±14 % per blade;
  - turf AO;
  - Foliage shading for back-lit translucency;
  - the lawn tint was made greener for both the ground and the blades (irrigated turf).

The maths is in GRAPHICS_MATH section 27.

**A bug found on the way.**
- At some pixels, MSAA extrapolated a blade's `v` slightly below 0, and `pow(v, 0.6)`
  returned NaN.
- The NaN spread through the reflection history and blackened every glossy surface in later
  frames, including rooms with no grass.
- `v` is clamped, and `pbr.frag` now writes 0 for any NaN or Inf (GRAPHICS_MATH section 28).

**Cost.** The worst case is the all-lawn view 0: 53.7 fps vs 57.2 in Phase 5.
- The first version, 2 LODs with a smoothstep falloff, ran at 50.6 fps.
- The 1/d² falloff and the third LOD halved the vertex work.

The tour and the drive lose about 2 fps at High (section 9).

## 3. Materials and textures

Every material in the brief was audited from identical close-up cameras.

**Already right, kept.**
- PBR scans at real-world scale with metric UVs.
- sRGB colour and linear data maps.
- Block compression: BC1/BC3 for colour, BC5 for normals, BC4 for roughness/AO.
- Full mipmaps and 16× anisotropic filtering.

**Changed.**

| Material | Change | Why |
|---|---|---|
| Kitchen / fireplace marble | roughness ×3.2 → ×5.0 (≈0.21 → 0.33) | polished to a mirror, it read as wet plastic; honed marble is what such kitchens use |
| Bath marble | ×3.6 → ×4.8 (≈0.24 → 0.32) | same reason |
| Driveway concrete | macro variation 0.2 → 0.08 | the large blotches looked like stains, not concrete |
| Lawn | tint (0.66, 0.86, 0.52) → (0.56, 0.86, 0.44) | the scan reads dry and yellow; now it matches the blades |

**Evaluated and not adopted.**
- *NVTT / BC7.* The existing BC1/3/4/5 sets showed no visible fault in the close-ups.
- *Nsight.* The per-pass GL timer queries (F2) located both regressions.
- *Substance Sampler.* Not free.
- *CUDA, OptiX, AMD CACAO.* No demonstrated need: SSAO plus contact shadows were kept.
- *Material Maker, Blender Cycles baking.* Not needed: no material lacked maps.
- *Filament, OpenPBR, Khronos glTF viewer.* Used as references: the BRDF is the same
  Cook-Torrance/GGX metallic-roughness model, and glTF imports map 1:1 onto it.

## 4. Car stability, gearbox and engine audio

**Shake.**
- The source was the frame/physics mismatch: fixed 60 Hz steps shown at about 90 fps advance
  the car in a 1-0-1-1-0 step pattern.
- The renderer now blends the last two physics states (lerp / slerp, wheels included), and
  the chase camera follows the blended pose.
- Judder is 0.42 mm RMS (28.7 mm without interpolation; `--no-interp` shows the old behaviour).
- A sleeping car returns its exact pose, so the cached shadows stay valid (GRAPHICS_MATH 29–30).

**Gearbox.**
- Jolt's automatic transmission went to neutral whenever the throttle was lifted.
- The box is now in manual mode, shifted in code like the AMG 9-speed MCT:
  - up-shift at `2300 + 3900 t²` rpm;
  - kick-down at 3000 rpm;
  - launch clutch slip and idle decoupling;
  - rev-matched rpm while braking;
  - traction control on wheel slip.

**Engine sound.**
- Source: Freesound #505321, "S63 AMG V8 Engine Revs" by marcelweiss, **CC0**. No game, film
  or manufacturer audio was used.
- `tools/audio/build_engine_layers.py` tracks the V8 firing frequency (`rpm / 15`) and
  flattens the pitch of four sections: idle 889, raised idle 1136, cruise 2031 and load
  1946 rpm. It then loops each one seamlessly.
- At runtime, `EngineSound` (inside the existing mixer):
  - resamples each layer to the live rpm, band-limited above 1.4×;
  - crossfades the layers with equal power in log-rpm, off-load vs on-load by √throttle;
  - adds overrun pops on lift-off, and road and wind noise by speed.
- The soundtrack follows rpm, throttle, gear and speed.
- `--record --drive` writes the same mix offline (`engine.wav`), so the driving video carries
  the real sound. `--engine-sweep out.wav` renders a scripted check; its spectrogram tracks
  `rpm / 15` without clipping.

## 5. Garage door

**The door.** Phase 5's door swung into the bay. It now retracts under the ceiling like a real
sectional door.

**Safety edge.** Every door, gate and slider is a kinematic (infinite-mass) body.
- Each physics step, the leaf's shape is tested at its next pose against the car (3 cm margin).
- If they would touch, the leaf stays put, the animation reverses, and a toast reports the
  obstruction.
- The door can therefore never lift, push or drag the car.

**Verification.** `--garage` runs the full workflow: drive in, park, close, reopen, reverse
until the car straddles the door line, close the door onto it, then reverse out.

| Check | Result |
|---|---|
| Car movement while the door closes | 0.0 mm |
| Car movement while the door reopens | 0.0 mm |
| Door closed onto the car | 2.4 mm (settling); 1 obstruction stop; door ends open |
| Judder while driving in and out | car 0.42 mm, vertical 0.03 mm, chase camera 0.19 mm RMS |

The results are deterministic across runs. `deliverables/phase6_garage_demo_1080p.mp4` shows
the same sequence.

## 6. Fixes

- **Living-room TV.**
  - The cause: its prompt switched the TV group in `apply()`, but `syncSwitches()` then reset
    the group from the switch state every frame, so the TV never came on.
  - The fix: the group is switched in `onSwitch`, the same path the Smart Home panel uses.
  - Verified with `--keytest`.
- **Bathtub.**
  - A floor-standing tub filler (1.02 m, spout over the rim) and a 72 mm slotted drain cap in
    brushed metal were authored in Blender (`tools/blender/author_furniture.py`) and placed on
    the tub's axis.
  - The towels now sit on their bar.
- **Floating book.** The stack in the living room now rests on the coffee-table drum.
- **Placement audit.** `tools/audit_placements.py` and `tools/glb_bounds.py` test every placed
  model's support against the layout export.
  - The real defects were fixed.
  - The rest are by design (wall-hung fixtures) or false positives (5 cm invisible physics
    boxes on the terrace).
- **Shadow cache regression.** The interpolated pose of a parked car flickered by about 1 µm,
  which re-rendered a sun cascade every frame (0.84 ms).
  - Fixed by returning the exact pose while the body sleeps, and by quantising the caster hash.
  - The parked view now spends 0.001 ms on shadows, as in Phase 5.

## 7. Lighting across the four phases

The four phases (afternoon, sunset, blue hour, night) were re-checked from the same cameras
(`*_day`, `grass_mid` at sunset, `exterior_bluehour`, `pool_night`, `car_night`,
`living_sunset`).
- The Phase 5 calibration (sky ratios, 3400 K white point, sun from the HDRI) held up, so it
  was not changed.
- No global lighting parameter was changed in Phase 6: the comparison sheets show no phase
  where a change would have been an improvement without retuning the others.
- The visible lighting changes are material-driven:
  - honed marble no longer throws mirror highlights;
  - the lawn's back-lit blades glow against a low sun;
  - the mowing stripes respond to the view direction in every phase.

## 8. Stability and verification

- **Builds.** Release and Debug x64 both build with 0 errors and 0 warnings from
  `SmartVilla.sln` (VS 2026 / v145).
- **Logs.** Every run logs 0 errors and 0 GL debug messages.
- **Regression tests:**
  - `--garage` (section 5);
  - `--keytest` (doors, panel, TV, get in, gate, drive, brake, get out);
  - `--engine-sweep`;
  - the 16 comparison cameras.

## 9. Performance

RTX 3060 Laptop GPU at 1920 × 1055, V-Sync off. Phase 5 numbers are from the `phase5` build
on the same machine.

| Benchmark | Phase 5 | Phase 6 | GPU ms (P5 → P6) |
|---|---|---|---|
| Walkthrough tour, High (60 s) | 93.3 fps, 1 % low 49.4 | 91.2 fps, 1 % low 50.7 | 10.57 → 10.83 |
| Driving loop, High (60 s) | 93.7 fps, 1 % low 46.5 | 91.2 fps, 1 % low 48.8 | 10.45 → 10.83 |
| View 0 (all lawn), High | 57.2 fps | 53.7 fps | |
| View 3 (house), High | 98.9 fps | 99.1 fps | |
The blades cost about 0.3 ms on average, and up to 1.1 ms when the lawn fills the screen.
Everything stays above 60 fps on average at High, with the 1 % lows slightly better than
Phase 5.

## 10. Licensing

All new third-party content is the engine recordings: four CC0 and three **CC BY** (noiseloop,
CC BY 3.0; pastori666, CC BY 4.0), credited in `docs/ASSETS.md`. The tub filler, drain and lawn
blades are authored in this project. No assets were purchased, no download restrictions were
bypassed, and no SDKs, drivers or proprietary GPU dependencies were added. See
`docs/ASSETS.md` → "Phase 6 assets".

## 11. Limitations

- **Grass:**
  - Blades don't cast shadow-map shadows. At 1–4 cm per shadow texel they would alias; the
    turf AO and the lawn's received shadows carry the look.
  - The benders are 3 points (feet, two axles), not a trail: blades spring back at once.
- **Engine audio (after the hotfix):**
  - No free, licence-clean, multi-layer recording of the AMG V8 exists. The bank combines
    four V8 engines; the AMG itself provides idle and rev cycles.
  - Real on-load cycles cover 3,600-5,000 rpm, and in the cabin 3,200-4,700. Elsewhere the
    neighbouring bank fills in, filtered towards load or overrun.
  - Above 5,000 rpm the on-load cycles are resampled by up to 1.3x.
  - A licensed multi-microphone dyno pack would improve this, but it would have to be
    purchased (not done without approval).
- **Garage:** the safety edge tests the car only, not the walking player (the character
  controller is pushed aside, as in Phase 5).
- **Textures:** no BC7 / NVTT pipeline (see section 3).

## 12. How to run

Open `SmartVilla.sln` in Visual Studio, select **Release | x64** and press **F5**. The working
directory and asset paths are already set up. Phase 6 modes:

```
SmartVilla.exe --garage [--no-interp]                  # garage door + judder test (log)
SmartVilla.exe --engine-sweep out.wav                  # engine sound check (drive cycle)
SmartVilla.exe --edgetest                              # paving-edge crossings (log)
SmartVilla.exe --entrytest                             # first frames after getting in (screenshots)
SmartVilla.exe --width 1920 --height 1080 --record DIR [--drive|--garage]
blender -b --factory-startup --python tools/blender/encode_video.py -- DIR out.mp4 30   # muxes DIR/engine.wav
tools/render_compare_views.sh <exe> <prefix> [high|ultra] [view ...]                     # comparison cameras
```

Controls are unchanged from Phase 5 (README section 3).

## 13. Targeted vehicle hotfix

Three issues from the manual review of Phase 6 were fixed. Nothing else changed: no change to
the architecture, textures, lighting, landscaping or renderer beyond the camera-cut flag.

**1. Engine audio.**
- Cause: one 6.2 s stationary rev clip, cut into four loops and pitch-shifted up to about
  3.5x, plus a synthetic order layer. The result was repetitive and buzzy, with no real
  load.
- Now: granular resynthesis from 887 single engine cycles of six licensed recordings
  (`docs/GRAPHICS_MATH.md` section 32, `docs/ASSETS.md`):
  - real exterior on-load pulls, real overrun decays and real idles;
  - an in-cabin bank for the driver's seat;
  - each cycle resampled by only a few percent, never looped;
  - ignition-cut upshifts with an exhaust crack, overrun crackle;
  - tyre roll and squeal, paving vs lawn, and wind, from the Jolt wheel telemetry.
- No game audio was used. The research found no free, game-ready, multi-rpm AMG pack, and
  nothing was purchased.

**2. First frame in the car.**
- Cause: the chase camera started 6.3 m behind the car, inside the garage under the door
  header. It had no collision, and its state was never reset on entry.
- Now:
  - Jolt sphere-cast camera collision, plus the garage bay as a camera-only volume;
  - the camera is computed from the car's transform in the entry frame;
  - an SSR history and exposure cut on camera switches.
- Section 33 has the details. No fade or black frame is used.

**3. Drops at the paving edges.**
- Cause: a hidden 15-18 cm step from the paving down to the lawn, larger than the 8.6 cm
  wheel droop.
- Now:
  - the terrain is brought flush (1.5 cm lip) within 0.3 m of the paving and feathered over
    2.5 m;
  - the suspension is unchanged.
- Section 34 has the details. Gravity, collision and the vehicle model are untouched.

**Verification.**
- `--edgetest`: peak vertical acceleration 3.7-6.9 m/s^2 at the edges (was up to 25).
- `--entrytest`: correct first frames.
- `--garage`: the parked car moves 1.4 / 0.6 / 2.9 mm (door closing / reopening / closing
  on the car; this is settling, and was 0.0 / 0.0 / 2.4 mm before the hotfix). One
  obstruction stop, door ends open. Chase-camera judder 0.18 mm RMS.
- `--engine-sweep`: spectrogram follows rpm/15, 1.0 % median error.
- These fixes have not been signed off. They are waiting for the manual review.

## 14. Refinements after review

A targeted pass on the approved build (6834ef0). No change to the architecture, assets or
the approved lighting.

- **Engine loudness and start crackle.**
  - The vehicle bus is 6 dB quieter, with a 9 kHz low-pass, a gentle compressor (2:1 above
    -26 dBFS, soft knee) and a soft limiter, and the master stage has a soft knee instead
    of a hard clip.
  - Live peak is now -11.9 dBFS (was -2.6) and rms -27.7 dBFS (was -16.3). Above 6 kHz the
    level is about 14 dB lower; pops and grass swish are quieter.
  - The crackle at start was the synthesised start sound: a sine multiplied by white noise,
    sample by sample. It is replaced by the real start of the CC0 Corvette recording, with
    the cranking low-passed and the granular idle faded in under the flare.
- **Garage remote on foot.**
  - R chose the nearer of the gate and the garage. From most of the driveway that is the
    gate, and from the car the gate always won within 45 m.
  - Now R drives the one you face (within 50 degrees), otherwise the nearer one.
  - Checked in the `--keytest` steps k37 and k38.
- **Off-road terrain.**
  - The physics height field matched the visual terrain to within 1 mm. The bounce came
    from the height function itself:
    - bilinear noise interpolation put slope kinks (up to 4 %) on every 4 m grid line;
    - 13-28 m FBM hummocks gave v^2 h'' of about 7 m/s^2 at 12-15 m/s.
  - Now Catmull-Rom (C1) noise interpolation, and within about 140 m of the estate the
    relief comes from the noise field low-passed with a 6 m Gaussian. The hills, slopes and
    distant landscape are unchanged.
  - `--edgetest` runs 6-9 (12-15 m/s on the grass beyond the road): peak vertical
    acceleration 0.3-1.2 m/s^2 (was 5.5-13) and no wheel airborne (was 23-127 frames). The
    paving edges and `--garage` are unchanged.
- **Clouds.** A procedural distant cloud deck in `shaders/sky.frag`:
  - one layer at 1.8 km, domain-warped FBM, self-shadowed;
  - lit by the HDRI's own sky near the sun and at the zenith, so it follows day, sunset and
    night;
  - background only: probe captures and the lighting cube maps are cloud-free, so the
    lighting is unchanged.
- **Vegetation LOD.**
  - Each LOD switch is now a dithered cross-fade over w = clamp(0.15 B, 1.5, 8) m around
    the switch distance B. Both levels are drawn with complementary screen-space masks (the
    same in the depth pre-pass and the shading pass), and shadows switch at the middle of
    the fade.
  - Applies to the trees, the hedges and the shrubs, at every quality level.
