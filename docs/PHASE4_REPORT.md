# Phase 4: Photorealistic Visual Polish, Professional Assets and Interaction Fixes

Phase 4 builds on the approved Phase 3 checkpoint (tag `phase3`, kept unchanged). The engine
is still the custom C++20 / OpenGL 4.5 core / FreeGLUT renderer, built with Visual Studio. No
Unity, no other graphics engine, no CUDA, OptiX or other proprietary GPU dependency, and no new
SDKs were added.

The phase applied the **asset-first policy**. Every complex secondary object is a licensed
professional asset that went through this pipeline:

1. search;
2. inspect;
3. download (free only);
4. prepare in Blender by recipe;
5. integrate;
6. verify in the engine render.

Objects covered: car, trees, grass, plants, beds, nightstands, armchair, art, rugs, towels,
TV and kitchen accessories. Only architecture, shaders, rendering algorithms and simple
supporting geometry (bed boxes, pool shell, stepping stones) are generated in code.

## 1. Results at a glance

| Area | Before (Phase 3) | After (Phase 4) |
|---|---|---|
| Car | Khronos *CarConcept* sample, which rendered as chrome red | Mercedes-AMG GT 63 (BlenderKit): graphite paint with clear coat, tinted glass, lit LED headlamps, red callipers |
| Pool | Small rectangle, plain water | 15.6 × 6.0 m vanishing-edge pool. Coping, bench steps, catch channel with spill sheet, 4 underwater lights, LED edge line, collider and paths updated |
| Water | Basic ripple and reflection | GPU Gems 1 ch. 1 wave sum with capillary dispersion, Fresnel, SSR reflection, refraction, Beer-Lambert absorption, sky in-scatter, Voronoi caustics projected along refracted sun rays, night glow from the pool-light group |
| Garden | Hedge row, sparse bare olive trees | Olive, pine, palm and birch trees with 3 LODs. Planted terrace beds (palms, molinia, agave, phlox, shrubs), flowering boundary shrubs, stepping-stone path, about 5,600 instanced grass clumps with distance fade |
| Living room | Empty marble chimney breast | 75" wall-mounted TV above the fireplace. Emissive screen in its own light group, toggled by **T** or **E** |
| Bedrooms | Authored placeholder beds, bare walls | Upholstered king beds, fluted nightstands, bouclé armchair, wool rugs, framed canvases, books, calathea |
| Baths | Dark and bare | Heated towel rails, hanging and folded towels, calathea, lighter and warmer marble, vanity glow at night |
| Kitchen | Marble niche hidden inside the carcass (Phase 3 bug), no accessories | Open marble niche with espresso machine and boards, fruit bowl on the island |
| Corridors | Bare plaster | Abstract canvases at the stair head, corridor end and entrance hall |

Side-by-side images (same camera, same time of day):

| File | Contents |
|---|---|
| `deliverables/phase3_vs_phase4_exterior.png` | Car (day, night), pool (day, night), garden, lawn close-up. Left column Phase 3, right column Phase 4 |
| `deliverables/phase3_vs_phase4_interior.png` | Fireplace / TV, master bedroom, kitchen, master bath |
| `deliverables/phase4_car_blender_vs_realtime.png` | The prepared car rendered offline in Blender Cycles (left) and in real time by the engine (right), same camera, same HDRI |
| `deliverables/phase4_day_to_night.png` | Garden view in all four phases; living room, aerial view, kitchen, bedroom, bath and TV at night |
| `deliverables/phase4_controls_keytest.png` | Frames from the scripted controls check (section 7) |
| `deliverables/phase4_walkthrough_day_to_night_1080p.mp4` | 80 s cinematic walkthrough at 1080p30, recorded frame-exact with `--record` (not committed: `*.mp4` is git-ignored) |

All individual frames are in `screenshots/phase4/` (git-ignored), named `before_*`, `after_*`,
`dn_*` and `keytest/k*`.

## 2. Asset pipeline (asset-first policy)

**Sources.**
- *BlenderKit:* free assets only, through its public search and download API.
  `tools/blenderkit.py` refuses non-free assets and needs no account, payment or authentication.
- *Poly Haven and ambientCG:* CC0.
- *Khronos sample assets:* CC BY 4.0.

**Steps.**
1. `tools/blenderkit.py search "<words>" --sheet out.png`: candidates with licence, triangle
   count and size, plus a thumbnail sheet for visual comparison.
2. `tools/blenderkit.py fetch <id> <local>`: downloads to `assets/downloads/blenderkit/<local>/`,
   with `meta.json` (name, author, licence, page URL).
3. `tools/blender/inspect_glb.py`: a Blender preview render under the project HDRI, with
   dimensions, triangles and materials.
4. `tools/blender/prepare_assets.py`, driven by a recipe in `assets/asset_recipes.json`. It
   produces `assets/models/prepared/<id>.glb`.
5. Placement in `src/showcase/Villa*.cpp`, then verification in engine renders (`--look`).

**Problems the preparation step solves.** Each one was found in an engine render, not in Blender:

| Problem | Seen as | Fix in `prepare_assets.py` |
|---|---|---|
| BlenderKit GLBs carry WebP textures and Draco meshes | magenta / missing textures (stb_image has no WebP) | images re-encoded to PNG/JPEG by real save, load, pack, `user_remap` (the exporter inspects the packed bytes), Draco not re-applied |
| Cycles-style cut-outs (Mix Shader with Transparent BSDF) | leaves as black quads | the mask is baked into the base-colour alpha (alphaMode MASK) |
| Grass blade atlas painted on black, no alpha | dark blotches on the lawn | `alpha_from_luma`: α = smoothstep(lo, hi, luminance) |
| Baked textures mapped through UV set 1 (`texCoord: 1`) | streaked, mirror-like nightstand; also affected the bed, art, towels, TV, kitchen items | only the UV layer the base-colour texture uses is kept, as TEXCOORD_0 |
| Assets modelled lying down, or with a desk stand | art at 48 × 60 m, TV on its foot | `rotate_x` through `matrix_world` (glTF imports use quaternions), `drop_parts` |
| Trees of 0.3 to 1.2 M triangles | frame time | three LODs by leaf-island thinning (GRAPHICS_MATH §19) |

**Selection.** Candidates that failed visual review were removed rather than kept:
- BMW M8, Audi e-tron GT and Lamborghini Revuelto (car alternatives);
- a pampas grass that rendered white;
- a "broadleaf" tree that was really a pine;
- two other grass assets;
- a patchwork rug with stray strips.

29 BlenderKit assets ship. Each is listed with author, licence and page in `docs/ASSETS.md`, and
`tools/write_assets_doc.py` verifies that each one is loaded by the scene.

## 3. Car

The **Mercedes-AMG GT 63** stands on the driveway in front of the garage, nose to the street.

**Preparation.**
- Decimated to 257k triangles.
- Studio sphere removed.
- Materials remapped to engine PBR (`asset_recipes.json` → `car_amg_gt`):
  - graphite metallic paint, metallic 0.85, roughness 0.36, clear coat 1.0 / 0.03;
  - tinted glass with 30% transmission;
  - 95% transmissive headlight covers;
  - mirror chrome, gloss-black grille, satin tyres, dark metallic rims.

**Blender vs real time.** `tools/blender/reference_render.py` renders the prepared GLB in
Cycles (128 samples, denoised, AgX) from the engine camera, under the same HDRI. Engine space
`(x, y, z)` maps to Blender space `(x, −z, y)`.

Both images (`deliverables/phase4_car_blender_vs_realtime.png`) agree on:
- size and framing (the car is about 320 px wide in both);
- paint value and clear-coat reflections;
- headlamp emission and tyre and rim materials.

The engine adds the scene context (architecture, IBL from the real surroundings, shadowed
driveway).

## 4. Pool and water

**Pool construction.**
- Shell: x −10.8…4.8, z 12.6…18.6, water 0.08 m below the coping, floor at −1.55 m.
- Bench steps at the east end.
- Vanishing south edge: the water surface runs over a wall topped 4 mm below the water line,
  into a catch channel whose water level is y = −0.34 m. A thin glass-mode spill sheet suggests the overflow.
- Two terrace levels. The terrace retaining wall is split, and its pool section is lowered to
  −0.25 m.
- Lighting and collision:
  - 4 underwater lights (pool light group, range 7.5 m);
  - a dim LED line under the channel;
  - a collider across the whole pool.
- Loungers moved to the east deck, and the stepping-stone path leads to the lawn.

**Water shading** (`shaders/pbr.frag`, maths in GRAPHICS_MATH §16):
- Six capillary-gravity waves. Their phase speeds follow ω² = gk + (σ/ρ)k³, they fade with
  pixel footprint, and the lost slope variance widens the sun glint.
- Schlick Fresnel (F₀ = 0.02), screen-space reflection, refraction of the opaque image.
- Beer-Lambert absorption σₐ = (0.40, 0.07, 0.035) m⁻¹, plus sky in-scatter.
- Night: the pool-light group adds a glow term. The underwater lights themselves are clustered
  point lights.
- Caustics: an animated Voronoi edge network (F₂ − F₁) with mean ≈ 1. It is projected along the
  Snell-refracted sun ray and absorbed with depth.
- No ocean waves, by design: it is a sheltered pool.

## 5. Landscaping

**Trees.**
- Placement is deliberate, never random scatter:
  - olives as specimen trees on the lower lawn, uplit at night;
  - pines screening the boundaries and framing the views;
  - palms in the terrace beds;
  - birches at the far north;
  - Poly Haven small trees (Phase 3 assets) as fillers.
- LOD bands are 0 / 10 / 22 m, and the canopy keeps its density at LOD 1 and 2 (leaf islands
  thinned, survivors enlarged).
- Foliage shading includes leaf translucency (back-lit transmission) and wind.

**Planting.** Steel-edged mulch beds on both terrace sides (palms, molinia grass rows, agaves,
a phlox edge, shrubs) and at the entrance (agaves, molinia). Shrubs and flowering bushes run
along the boundaries.

**Lawn grass.**
- About 5,600 instanced BlenderKit grass clumps, about 1.5k triangles each, auto-batched into
  instanced draws. They grow out of the textured lawn within 8.5 m of the camera.
- The fade, ground-normal shading and SSAO/contact-shadow exclusion are explained in
  GRAPHICS_MATH §17. The first attempt rendered as dark blotches: SSAO and contact shadows ran
  around every clump, flipped back-face normals pointed at the soil, and the texture had no alpha.
  The final version adds blade detail at walking height without changing the lawn's tone.

**Shadows.** The cascade seam (GRAPHICS_MATH §18) was found on the lawn and fixed for the
whole scene.

## 6. Interiors

The aim was to lift the weak rooms without over-decorating. Every added object is a licensed asset:

- **Living room:**
  - the TV, in its own light group: emissive screen with a garden still rendered by the
    engine, plus a soft glow point light;
  - books on the coffee table;
  - an abstract canvas in the entrance hall.
- **Master bedroom:**
  - Ultima upholstered king bed and fluted nightstands with lamps and books;
  - Pearl beige wool rug and bouclé armchair beside a side table;
  - a Rothko-inspired canvas on the plaster wall;
  - a calathea in the window corner.
- **Bedroom 2:** king bed, nightstands, a patterned modern rug, and a gestural canvas on the
  solid north wall (first placed over the window, then moved).
- **Baths:**
  - heated towel rails, hanging and folded towels, a calathea by the tub;
  - marble made lighter and warmer;
  - a vanity glow at night.
- **Kitchen:**
  - the Phase 3 carcass box covered the marble niche, which is now open;
  - espresso machine and cutting boards in the niche, fruit bowl on the island.
- **Corridors:** a large abstract canvas on the stair-head corridor wall (first placed in
  front of the north glazing, then moved), and a smaller one at the corridor end.

## 7. Controls: fixes and verification

**Already in the `phase3` checkpoint (verified then with real OS input via `SendInput`):**
- the keyboard-layout fix: FreeGLUT truncated non-Latin WM_CHAR, so WASD did nothing on the
  Arabic layout;
- the on-screen controls panel, shown at start and toggled with H / F1.

**New in Phase 4:**
- **T** toggles the TV;
- the hover prompt names the TV ("E / click: Switch on Television");
- the controls panel lists the TV.

**Stair bug, found and fixed in Phase 4.** At the top of the stair, the player fell through
the first floor to the ground floor. The verification below caught it. Fix: a walk strip over
the 40 mm joint at the stair head, and the walker refuses drops of more than 1.5 m (GRAPHICS_MATH §15).

**Verification method.** A second OS-level `SendInput` session was declined at the permission
prompt twice, and was not retried. In its place, `SmartVilla.exe --keytest` feeds every key
through the same GLUT keyboard callbacks a physical key press reaches (`sKeyDown`, `sKeyUp`,
`sSpecialDown`). Only the operating-system delivery, already verified above, is skipped. Each
step logs the resulting state and saves a frame with the overlay to `screenshots/phase4/keytest/`.

| Step | Result (from the log) |
|---|---|
| Start | first-person camera, controls panel, High quality, afternoon |
| H | panel toggles |
| W held 1 s / released | walks 1.8 m, stops |
| ← held | turns |
| Q × 4 | Ultra → Low → Medium → High, with a toast each time |
| V | flies to "Terrace lounge" |
| Look at the TV | hover prompt "Television" |
| E / T / T | TV on / off / on, emissive screen follows |
| 4 | garage door opens (rotation + lift) |
| 3 | bedroom curtains close (scaling), then open again |
| W up the stair | eye 1.62 → 5.22 m, then continues along the first floor (z 5.45 → −5.56) |
| W down the stair | 5.22 → 1.63 m, back in the hall |
| K | afternoon → sunset transition |
| F11 / F11 | 1600×900 → 1920×1080 fullscreen → 1600×900 |
| F1 | panel toggles |

Result: 0 errors logged and 0 GL debug messages. **Remaining manual check for the user:** the
same keys on the physical keyboard, and the mouse look (right-drag or M).

## 8. Performance

Measured on an RTX 3060 Laptop GPU at 1920 × 1080 fullscreen, High preset, V-Sync off, over a
60 s cinematic tour (`--benchmark 60`).

| | Phase 3 High | **Phase 4 High** |
|---|---|---|
| Average FPS | 129.7 | **119.5** |
| 1% low FPS | 61.0 | **60.9** |
| p95 / p99 / max frame | 11.5 / 14.8 / 23.0 ms | **11.0 / 14.1 / 19.8 ms** |
| GPU time (avg) | n/a | 8.25 ms |
| Draw calls (last frame) | n/a | 302 (auto-instanced) |
| Process RAM / VRAM (all processes) / textures | n/a | 2.28 GB / 1.74 GB / 541 MB |
| Startup | n/a | 8.6 s |
| GL errors / logged errors | 0 / 0 | 0 / 0 |

**Fixed viewpoints** (5 s each, `--view N`), as average FPS and p99:

| View | 0 Garden | 1 Terrace | 2 Living | 3 Fireplace | 4 Gallery | 5 Kitchen |
|---|---|---|---|---|---|---|
| FPS / p99 | 77.7 / 14.6 ms | 87.8 / 12.8 | 109.1 / 10.6 | 127.3 / 9.2 | 105.6 / 10.9 | 130.3 / 9.0 |

| View | 6 Dining | 7 Bedroom | 8 Bath | 9 Balcony | 10 Driveway | 11 Aerial |
|---|---|---|---|---|---|---|
| FPS / p99 | 100.6 / 11.0 | 149.9 / 8.0 | 133.9 / 8.8 | 106.1 / 10.7 | 90.5 / 12.0 | 66.8 / 16.9 |

**Optimisations made to keep the 60 FPS target with the heavier assets:**
- Decimation for bed plants seen only up close:
  - molinia 32k → 16k triangles;
  - phlox 34k → 17k;
  - shrub 35k → 17k;
  - flowering bush 68k → 55k.
- Tree LOD bands tightened from 11/28 to 10/22 m.
- Pine LOD 0 thinned from 315k to 161k triangles.
- The grass ring is limited to 8.75 m.
- Grass is excluded from the SSAO depth.

The aerial view (the whole site, all trees at LOD 1/2) is the worst case: 66.8 FPS average, and
its p99 frame is 16.9 ms (59 FPS).

## 9. Licensing

- 29 BlenderKit assets: 27 under the BlenderKit Royalty Free licence and 2 under CC0.
  - Use in a project is allowed.
  - They are not redistributed as stand-alone files: `assets/downloads/` and `assets/models/`
    are git-ignored.
- Poly Haven and ambientCG assets are CC0. Khronos GlamVelvetSofa is CC BY 4.0, with the
  attribution text in `docs/ASSETS.md`.
- No paid assets, no authentication or download restrictions bypassed, and no Phase 1 assets.
- **Rebuilding the assets on a fresh checkout:**
  1. `python -I tools/fetch_assets.py .`
  2. `python -I tools/blenderkit.py fetch-manifest`
  3. `blender -b --factory-startup --python tools/blender/prepare_assets.py` (no arguments
     rebuilds every recipe).
- The TV still (`assets/textures/tv/villa_feed.jpg`) is an engine render of this project.

## 10. References followed

- **GPU Gems 1, ch. 1** (Finch, *Effective Water Simulation from Physical Models*): sum of
  directional waves with analytic normals.
- **Filament and the Khronos glTF Sample Viewer:** the conventions the PBR path follows.
  - glTF metallic-roughness inputs, F₀ = 0.04 for dielectrics.
  - GGX with height-correlated Smith visibility.
  - Split-sum IBL with a BRDF LUT.
  - These were checked against the imported glTF materials (clear coat on the car, KHR
    transmission on glass).

## 11. Limitations

- **Bath by day:** the master bath has a single north window and stays cool and dim with the
  lights off. This is physically right; it reads warmly at blue hour and night.
- **Grass:** only near the camera (by design). Beyond 8.5 m, the lawn is the ground texture.
- **TV:** shows a still image, not video.
- **Walkthrough:** the camera passes close to the master-bedroom door jamb for about half a second.
- **Aerial view:** the worst case, at the 60 FPS edge (p99 16.9 ms).
- **Ultra preset:** for stills, as in Phase 3.

## 12. How to run

- Open `SmartVilla.sln` in Visual Studio, select **Release | x64**, and press F5. Alternatively,
  run `bin\Release\SmartVilla.exe` directly.
- The program starts in first-person mode on the lawn with the controls panel open. H hides it.
- Automated modes:

```
SmartVilla.exe --keytest                                   # controls check (section 7)
SmartVilla.exe --fullscreen --quality high --benchmark 60 --label final
SmartVilla.exe --look "18.5,1.5,-16.5;13.25,0.6,-10.6;50;night;car_night"
SmartVilla.exe --fullscreen --width 1920 --height 1080 --record DIR
```
