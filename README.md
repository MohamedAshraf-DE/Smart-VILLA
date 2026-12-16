# Smart Villa

**A real-time, interactive luxury villa on a coastal estate, rendered by a custom OpenGL 4.5
engine written in C++20.**

You wake up in the master bedroom of a two-storey modern villa. You can walk through every room,
open doors, curtains, drawers and the fridge, and switch lights, the TV, the fireplace and the
showers. Outside are the garden and the roof terrace. In the garage, you can take a Mercedes-AMG
GT 63 out through the gate and drive the coastal loop road, at any time of day and in the rain.

There is no game engine. FreeGLUT opens the window and the OpenGL context. Everything above the
GL API is the project's own code: the renderer, scene graph, materials, lighting, post-processing,
UI, interaction system, audio mixer, and the procedural villa, site, coast and road.

![The villa from the pool terrace](docs/images/hero_pool_day.jpg)

![The mountain road](docs/images/phase9_road.jpg)

![The arrival at the town sign](docs/images/silent_hill_arrival.jpg)

| | |
|---|---|
| ![Aerial view at blue hour](docs/images/aerial_bluehour.jpg) | ![Living room at sunset](docs/images/living_sunset.jpg) |
| ![Pool at night](docs/images/pool_night.jpg) | ![Driving in the rain](docs/images/rain_drive.jpg) |
| ![Kitchen and dining](docs/images/kitchen.jpg) | ![Master bedroom](docs/images/bedroom.jpg) |
| ![Double-height living room with fireplace](docs/images/fireplace.jpg) | ![Bathroom](docs/images/bath.jpg) |
| ![Garden and lawn](docs/images/garden_day.jpg) | ![Procedural lawn blades, close up](docs/images/lawn_close.jpg) |
| ![The car on the driveway](docs/images/car_day.jpg) | ![The car at night](docs/images/car_night.jpg) |
| ![Roof terrace](docs/images/roof_terrace.jpg) | ![Bedside clock radio](docs/images/bedside_radio.jpg) |

*All images are frames rendered by the engine (Ultra settings, NVIDIA RTX 3060 Laptop GPU), only resized for this page.*

---

## Contents

1. [Main features](#1-main-features)
2. [Rendering engine and technologies](#2-rendering-engine-and-technologies)
3. [Graphics techniques](#3-graphics-techniques)
4. [Physics](#4-physics)
5. [Audio](#5-audio)
6. [Software architecture](#6-software-architecture)
7. [System requirements](#7-system-requirements)
8. [Building with Visual Studio](#8-building-with-visual-studio)
9. [Recreating the assets](#9-recreating-the-assets)
10. [Optional music](#10-optional-music)
11. [Keyboard controls](#11-keyboard-controls)
12. [Command-line modes](#12-command-line-modes)
13. [Development journey](#13-development-journey)
14. [Asset credits and licensing](#14-asset-credits-and-licensing)
15. [Documentation](#15-documentation)

---

## 1. Main features

* **A mountain road.** From the estate gate, a 5.65 km road climbs through a scanned conifer forest
  that moves in the wind and in the wake of the car, crosses a misty bay on a long bridge and ends in
  maple woods with old timber houses, with nitro, drifting and crash physics.
* **Rainy dusk (Phase 10).** A fifth mood with a wet, mirror-like road, motion blur and drops on the lens.
* **The arrival at Silent Hill (Phase 9.1).** The first time you drive up to the town sign, the fog
  closes in and a live cinematic takes over, then hands the wheel back in the rain. **Y** replays it.
* **The villa, generated in code.** Two storeys plus a roof terrace, built from code: walls with
  openings, slabs, panoramic glazing with mullions, cedar cladding, oak slats, glass
  balustrades, floating stairs, fireplace, terrace, an infinity pool, the garage, the estate
  boundary, gates, the road and the coastline.
* **Interiors.** Living, dining and kitchen, a double-height lounge, the master suite with a
  freestanding tub and rain showers, plus furniture authored in Blender by script and licensed
  models.
* **A working smart home.** Every door, slider, curtain, drawer, the fridge, oven, hob, taps,
  showers, garage door and gates animate and have physical collision. There are lighting
  circuits per room with wall switches, context prompts (`[E] Open Bedroom door`), and a
  Smart Home panel (**U**) that controls everything.
* **A drivable car.** An AWD vehicle simulation with suspension, a 9-speed MCT-style gearbox and
  traction control. It has head and brake lamps, chase and driver's-seat cameras, a remote for
  the gate and garage, and a garage door with a safety edge that never closes onto the car.
* **A coastal estate.** A FastNoise2 landscape, beach and an animated sea with sun glint,
  distant hills and neighbouring villas, a street-lit loop road, a procedural mown lawn whose
  blades bend under wind, feet and tyres, and trees with LODs.
* **Time of day and weather.** Afternoon, sunset, blue hour and night, with blended
  transitions. **Rain** brings wind-blown streaks, wet and glossy surfaces, puddles with ripple
  rings, a rippling pool and sea, an overcast sky, and rain sound.
* **An experience, not a viewer (Phase 7).** It opens fullscreen at the display's native
  resolution with a wake-up sequence: the eyes blink open, you sit up and stand beside the bed.
  A bedside clock radio and a car stereo play your own music, spatially mixed with the engine.

## 2. Rendering engine and technologies

| Layer | Technology |
|---|---|
| Language | C++20 (MSVC, Visual Studio 2026, toolset v145), GLSL 4.50 |
| Graphics API | OpenGL 4.5 **core profile**, Direct State Access, compute shaders, no fixed-function calls |
| Window, context and input | FreeGLUT 3.8; GLEW for function loading |
| Maths | GLM |
| Model import | Assimp (glTF / GLB, metallic-roughness PBR, embedded textures) |
| Images and fonts | stb_image, stb_image_write, stb_truetype |
| Physics | Jolt Physics 5.7 |
| Mesh processing | meshoptimizer (vertex cache / overdraw optimisation, far-LOD simplification) |
| Terrain noise | FastNoise2 (OpenSimplex2 fBm, C API) |
| Audio | WinMM `waveOut` mixer (own code); Windows Media Foundation to decode local music |
| Offline tooling | Python 3 (asset download, project generation), Blender 5.2 in background mode (asset preparation) |

Draws are instanced: items with the same mesh and material share one draw call, and their
matrices are passed in a shader storage buffer. Camera and lighting data reach every shader
through two std140 uniform buffers, and textures use fixed binding units, so the C++ code never
looks up sampler uniforms.

**Frame pipeline:**

```
Scene update   camera, physics interpolation, animations, light fades, day phase, weather
 1 Shadows     sun: 2 cascades (PCSS); spot lights: 4096² atlas of 16 tiles. Static casters are
               cached, and only dynamic casters (the car) are redrawn each frame
 2 Probes      11 room light probes (cube-map array), 3 bounces at start, then a few faces per frame
 3 Culling     compute shader: clustered lights (64 px tiles × 24 log-depth slices)
 4 Prepass     depth + view-space normals -> SSAO, contact shadows, SSR, water depth
 5 Main pass   4× MSAA RGBA16F: opaque PBR -> sky -> transparent (glass, water) -> resolve
 6 History     mip-mapped copy of the HDR frame (next frame's screen-space reflections)
 7 Exposure    128-bin log-luminance histogram, percentile mean, eye adaptation in EV/s
 8 Bloom       6-level progressive down/up-sample with Karis averaging
 9 Tone map    exposure, white balance, grade, AgX, sRGB, dither (+ wake-up eyelids and blur)
10 Overlay     text UI (one batched draw), present
```

## 3. Graphics techniques

* **Physically based shading:** Cook-Torrance with GGX, height-correlated Smith visibility and
  Schlick Fresnel, in glTF metallic-roughness conventions. Shading models for standard, foliage
  (thin translucency) and flame surfaces. Clear coat on the car paint.
* **Image-based lighting:** HDRI skies with sun extraction, a split-sum pre-filtered environment
  and BRDF LUT (Karis 2013), and box-projected interior probes so that reflections line up with
  the walls.
* **Shadows:** percentage-closer soft shadows (contact-hardening penumbrae), two sun cascades
  with a seam fix, a spot-light shadow atlas, screen-space contact shadows, and a
  static/dynamic shadow cache.
* **Ambient occlusion:** SSAO with multi-bounce correction (Jimenez et al. 2016) and specular
  occlusion.
* **Clustered lighting:** up to 256 lights, culled per cluster by a compute shader
  (Olsson et al. 2012), with white-balanced lamp colours (von Kries).
* **Reflections:** screen-space reflections from the previous frame, with probes and the sky as
  fallbacks.
* **Water:** the pool and sea use a sum of directional waves with analytic normals (GPU Gems 1
  ch. 1). They add Fresnel, refraction, Beer-Lambert absorption, Voronoi caustics projected
  along refracted sun rays, and rain ripples.
* **Lawn:** procedural grass blades (GPU Gems 1 ch. 7) at 576 blades/m², with density falloff
  over three LODs, wind gusts, interaction with feet and tyres, and mowing stripes.
* **Vegetation and LOD:** whole leaf-island thinning for tree LODs, meshoptimizer far LODs, and
  an LOD cross-fade.
* **Wet surfaces:** rain darkens porous materials and makes them glossy (after Lagarde 2013).
  It adds puddles and ripples, and never reaches covered or indoor areas.
* **HDR pipeline:** histogram auto-exposure with per-phase limits, bloom, AgX tone mapping (with
  ACES and Reinhard selectable), colour grade, and dither.
* **Anti-aliasing:** 4× MSAA with a depth pre-pass and invariant positions.

The mathematics behind each technique is written up in
[`docs/GRAPHICS_MATH.md`](docs/GRAPHICS_MATH.md) (34 sections).

## 4. Physics

Jolt Physics sits behind a small pimpl wrapper (`src/physics/PhysicsWorld`) that uses GLM types.

* **World:** a static compound of collider boxes for the architecture and furniture, plus
  height fields for the landscape.
* **Walking:** a `CharacterVirtual` controller follows stairs, slopes and the terrain, and
  collides with walls, furniture and closed doors.
* **Doors and gates:** kinematic bodies. Sweep tests against the car stop and reopen the garage
  door when it meets an obstruction.
* **Car:** a `VehicleConstraint` with AWD, suspension and a compound body. On top of it sit
  9-speed MCT-style shift logic, traction control and a hand brake. The simulated pose is copied
  onto the imported model's wheel and calliper nodes.
* **Smooth motion:** physics runs at a fixed 60 Hz, and the renderer interpolates between the
  last two states. Frame-to-frame car judder fell from 28.7 mm to 0.4 mm RMS.

## 5. Audio

A custom WinMM `waveOut` mixer (`src/audio/`):

* **Feedback and ambience:** door, drawer and switch sounds, running water with distance gain,
  and rain.
* **Granular V8 engine:** the engine is resynthesised from thousands of single engine cycles
  cut from real recordings (CC0 / CC BY, see credits). At run time, the cycle nearest to the
  current rpm and load is played with only a few percent of resampling. There are separate
  on-load / off-load banks, a recorded starter sound, and different interior and exterior
  characters.
* **Spatial radio:** the bedside radio is heard from the nightstand. It is quieter and duller
  outside the room, with walls and doors acting as a low-pass filter.
* **Car stereo:** music is cross-faded between tracks and ducks the engine, tyres and wind by
  about 4.5 dB. It is clear in the driver's seat and muffled from the chase camera.
* **Local music decoding:** Windows Media Foundation decodes the music at run time, with a
  sample-accurate seek to each track's start time. The files are never modified or copied.

## 6. Software architecture

```
SmartVilla.sln               solution (Debug|x64, Release|x64)
SmartVilla/                  SmartVilla.vcxproj (+ .filters), generated by tools/gen_vcxproj.py
src/core/                    application, GLUT callbacks, input, logging, paths, timer, loading progress
src/render/                  renderer, shaders, meshes, primitives, textures, materials, IBL, shadows, text overlay
src/scene/                   scene graph (TRS hierarchy), lights, camera, scene container
src/anim/                    interactive objects (doors, sliders, curtains, drawers, switches, water), picking
src/physics/                 Jolt world: static collision, height fields, kinematic doors, character, vehicle
src/audio/                   mixer, feedback sounds, granular engine (EngineSound), music decks (Music)
src/assets/                  glTF/GLB loading (Assimp) -> scene nodes + PBR materials
src/diag/                    GPU timer queries, frame-time statistics, RAM/CPU/VRAM sampling
src/showcase/                the procedural villa: ArchKit, Villa* builders, VillaWorld (coast, road,
                             boundary, roof terrace), VillaInteractive, Car (driving controller)
shaders/                     GLSL 4.50 (shared code in shaders/common/)
assets/                      asset_manifest.json (licences), asset_recipes.json, engine audio, TV still
tools/                       asset download, project generation, Blender scripts, audio tools, FastNoise2 build
third_party/                 FastNoise2 headers and the library licences
deliverables/                recorded videos (local only, not in the repository)
export/                      villa_layout.json (placement data for a Unity HDRP port), layout plan
docs/                        architecture, graphics maths, assets, phase reports, README images
```

Design principles:

* **The engine and the content are kept apart.** The engine (`core/ render/ scene/ anim/ assets/
  diag/ physics/ audio/`) knows nothing about the villa. `showcase/` describes the villa, so new
  rooms and features never touch the renderer.
* **Modules are small and explained.** Every header begins with a comment saying what the module
  does and why.
* **Built-in verification.** Automated capture, key-test, benchmark, recording and audio-render
  modes exercise the real program end to end.

Details are in [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).

## 7. System requirements

| | Minimum / tested |
|---|---|
| OS | Windows 10 or 11, 64-bit |
| GPU | OpenGL 4.5 capable. Tested on an NVIDIA GeForce RTX 3060 Laptop GPU (6 GB) |
| Compiler | Visual Studio 2026 (v18) with the **Desktop development with C++** workload (toolset v145) |
| Libraries | [vcpkg](https://github.com/microsoft/vcpkg) in classic mode, triplet `x64-windows` |
| Asset tools | Python 3.10+, Blender 5.2 (only to prepare assets), Git for Windows (Git Bash) |
| Disk | about 3 GB for the downloaded and prepared assets |

## 8. Building with Visual Studio

### 8.1 Install the libraries (once)

```bat
git clone https://github.com/microsoft/vcpkg C:\vcpkg
C:\vcpkg\bootstrap-vcpkg.bat
C:\vcpkg\vcpkg install freeglut glew glm assimp stb joltphysics meshoptimizer --triplet x64-windows
```

If vcpkg is installed somewhere other than `C:\vcpkg\`, either set the environment variable
`SMARTVILLA_VCPKG` and run `python tools/gen_vcxproj.py`, or pass
`/p:VcpkgRoot=D:\path\to\vcpkg\` to MSBuild.

### 8.2 Build FastNoise2 (once)

FastNoise2 is not in vcpkg. Its headers are vendored in `third_party/FastNoise2/include`, and
its static libraries are built from the pinned v1.1.1 source. From **Git Bash**, in the
repository folder, run:

```bash
bash tools/build_fastnoise2.sh
```

This creates `third_party/FastNoise2/lib/Release/FastNoise.lib` and
`third_party/FastNoise2/lib/Debug/FastNoiseD.lib`. The script uses the CMake that ships with
Visual Studio 2026 Community. For another edition, edit the `CMAKE=` line.

### 8.3 Prepare the assets (once)

See [section 9](#9-recreating-the-assets).

### 8.4 Build and run

1. Open `SmartVilla.sln` in **Visual Studio 2026**.
2. Set the configuration to **Release** and the platform to **x64**.
3. Select **Build ▸ Build Solution** (Ctrl+Shift+B). vcpkg copies the required DLLs next to
   the executable.
4. Select **Debug ▸ Start Without Debugging** (Ctrl+F5). The working directory is the solution
   folder, and the program also finds `assets/` and `shaders/` by itself, so
   `bin\Release\SmartVilla.exe` can be started by double-clicking it.

Command-line equivalent:

```bat
"C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\amd64\MSBuild.exe" SmartVilla.sln /p:Configuration=Release /p:Platform=x64 /m
```

Use **Release** to explore the villa (about 8 s start-up behind a loading screen). The
**Debug** build creates a KHR_debug context that logs every driver message. It takes about a
minute to start, because unoptimised Assimp parses about 2.2 M imported triangles.

## 9. Recreating the assets

The repository contains the code, shaders, tools, the licence manifest
(`assets/asset_manifest.json`) and the Blender recipes (`assets/asset_recipes.json`). The
downloaded textures, HDRIs and models are **not** stored in it: some licences do not permit
redistribution, and the files are large. The scripts below download them from their original
sources and prepare them exactly as they were for the release. Run them from the repository
root:

```bat
:: 1. Poly Haven (CC0), ambientCG (CC0) and Khronos glTF sample models (CC BY 4.0)
python -I tools/fetch_assets.py .

:: 2. Free BlenderKit models listed in the manifest (BlenderKit Royalty Free / CC0)
python -I tools/blenderkit.py fetch-manifest

:: 3. Tree and boulder LODs from the Poly Haven originals
blender -b --factory-startup --python tools/blender/prepare_vegetation.py -- .

:: 4. The project's own furniture, fixtures and planting (authored by script)
blender -b --factory-startup --python tools/blender/author_furniture.py -- .

:: 5. Engine-ready GLBs from the BlenderKit downloads (one recipe per asset)
blender -b --factory-startup --python tools/blender/prepare_assets.py
```

* The scripts download only free assets from the official APIs. No account, payment or
  authentication is used or bypassed. Re-running `fetch_assets.py` is safe: files that already
  exist with the expected size are skipped.
* The engine sound bank (`assets/audio/*.wav`) is included in the repository, so no step is
  needed for it. To rebuild it from the original Freesound recordings, use
  `tools/audio/decode_audio.py` and `tools/audio/build_engine_grains.py`.
* `docs/ASSETS.md` lists every asset with its source, author, licence and modifications. Run
  `python tools/write_assets_doc.py` to regenerate it from the manifest.

## 10. Optional music

The bedside radio and the car stereo play **your own** audio files. No music is included in this
repository.

1. Create a folder named `Music` in the repository root (it is git-ignored).
2. Put up to four `.mp3`, `.m4a`, `.wma`, `.wav` or `.aac` files in it.
3. Tracks are assigned to keys **1-4** in name order, and the bedside radio plays track 1. Two
   start times are built in for the author's own files: a file name containing `denver` is put
   first and starts at 1:42, and one containing `abd` is put second and starts at 1:27. Every
   other track starts at 0:00.

Without the folder, the radio and the stereo are silent and everything else works unchanged.

The arrival at the mountain town sign uses one more local recording, the narration, which is also
git-ignored and never distributed. Put it in the repository root, `Music` or your Downloads folder,
with `silent hill` and `letter` in its name; it plays from 1:42. Without it the sequence runs in silence.

## 11. Keyboard controls

Press **H** or **F1** in the program for the controls panel. Keys are read by physical position,
so they work on any keyboard layout.

| Key | Action |
|---|---|
| **W A S D** | walk (Shift = run, Ctrl = slow) |
| mouse drag, arrow keys, or **M** to capture the mouse | look around |
| Space, Enter, E, a movement key or a click (at start) | skip the wake-up sequence |
| **E** or left click | what the prompt shows: open / close a door, slider, drawer, fridge, curtains or gate; switch lights, TV, radio, oven, hob, tap or shower |
| **U** | Smart Home panel (↑ ↓ select, Enter or click toggles) |
| **E** at the car's driver door | get in; **E** again (when stopped) gets out |
| **R** | remote: opens / closes the main gate or the garage, whichever is nearer |
| **W / S, A / D, Space** (driving) | throttle / brake then reverse, steer, hand brake (tap it in a bend at speed to start a drift; hold the slide with throttle and counter-steer) |
| **Shift** (driving, with throttle) | nitro: about 4 s of boost from a full tank, refilled in ~12 s (HUD bar, bottom right) |
| **Z** (driving) | after a crash or a run off the road: puts the car back on the road where it left it, upright and facing the way it was going |
| **C, L** (driving) | chase ⇄ driver's-seat camera, headlights |
| **B** (driving) | motion blur on / off |
| **1 2 3 4, M** (driving) | play music track 1-4, pause / resume the music |
| **Y** | replay the arrival at the mountain town sign (it plays by itself once per session, the first time you drive uphill towards the sign); **Enter** or **Esc** skips it |
| **Tab, N** | orbit camera; free fly without collision (Space up, C down) |
| **V / B** | next of 12 viewpoints / cinematic walkthrough |
| **1-6** (on foot) | entrance pivot / dining sliders / curtains / garage / balcony slider / bedroom door |
| **K** | time of day: afternoon → sunset → blue hour → night → rainy dusk (starts the rain) |
| **Q** | rain on / off |
| **J** | wind on / off (trees, plants and the lawn ease to rest or back into the wind; also while driving) |
| **L O P F T** | interior lights / exterior lights / pool / fireplace / TV |
| **F2** | performance overlay (FPS, per-pass GPU times, draw calls, RAM, VRAM) |
| **F3-F8** | toggle shadows / SSAO / image-based light / interior probes / bloom / normal maps |
| **F9 / F10** | tone mapper / MSAA |
| **X, + / −** | auto exposure on / off, exposure compensation |
| **`** then **G** or **R** | developer mode, then debug views / reload shaders |
| **F11 / F12 / Esc** | leave or re-enter fullscreen / screenshot / quit |

## 12. Command-line modes

```
SmartVilla.exe --windowed                      interactive session in a window instead of fullscreen
SmartVilla.exe --capture [--only TEXT]         every viewpoint in every day phase -> screenshots/
SmartVilla.exe --look "ex,ey,ez;tx,ty,tz;fov;day|sunset|bluehour|night|rainydusk;name[;rain,...]"
                                               one shot from an exact camera
SmartVilla.exe --keytest                       scripted controls check through the GLUT callbacks, with logged state
SmartVilla.exe --benchmark 60 [--drive]        walkthrough or driving benchmark; JSON + CSV in benchmark/
SmartVilla.exe --record DIR [--drive|--garage] offline 30 fps frame recording (encode with tools/blender/encode_video.py)
SmartVilla.exe --cinematic [KM/H] [--phase P]  starts with the arrival at the town sign; with --offscreen or --record DIR
                                               it runs unattended (60 fps frames + soundtrack) and exits
SmartVilla.exe --garage [--no-interp]          garage-door safety and judder test
SmartVilla.exe --engine-sweep out.wav          scripted engine sweep rendered to WAV
SmartVilla.exe --music-test out.wav            music decks rendered offline (needs the Music folder)
SmartVilla.exe --gldebug                       debug context in a Release build
```

Every start writes `export/villa_layout.json`, which holds the model placements, lights, probes,
colliders, a terrain height grid and the viewpoints, for rebuilding the villa in Unity HDRP.

## 13. Development journey

The project was built in reviewed phases, each approved before the next one started. This tree
holds the final phase only. Earlier states, with their reports and comparison sheets, remain in the
commit history and under the tags `phase2` to `phase5` and `v1.0.0` (Phase 7).

| Phase | Result |
|---|---|
| **1. Concept** | The initial concept stage, before this repository's history begins. No Phase 1 assets are used in the project. |
| **2. Living-room prototype** | One modern living room as a visual-quality prototype: the OpenGL 4.5 core + FreeGLUT engine, PBR, PCSS shadows, IBL, SSAO, bloom, tone mapping, Poly Haven assets. |
| **3. The full villa** | Both storeys generated in code (`ArchKit`), clustered lighting for 101 lights, histogram auto-exposure, four calibrated skies, room probes, furniture authored in Blender by script, layout export for Unity. |
| **4. Photorealistic polish** | Licensed BlenderKit models prepared by recipe, the AMG GT model, pool water with caustics, landscaping, the TV, tree LODs, cascade seam fix, a controls verification suite. |
| **5. Interactive smart estate** | Jolt Physics (walking, doors, vehicle), the smart-home panel and devices, the drivable car, the FastNoise2 coastal landscape, sea, loop road and boundary, the roof terrace, a loading screen, shadow cache and far LODs. |
| **6. Refinement** | Procedural lawn blades, render interpolation, MCT-style gearbox and traction control, granular V8 audio from real recordings, garage-door safety edge, chase-camera collision, clouds, off-road terrain, LOD cross-fade. |
| **7. Final immersive experience** | Ultra-only fullscreen start at native resolution, the wake-up sequence, the bedside clock radio, the car stereo mixed with the engine, and switchable rain with wet surfaces and sound. |
| **8. Mountain road** | A 4.3 km mountain road from the estate gate, motion-aware temporal HDR resolve, nitro, drift and crash physics. ([notes](docs/MOUNTAIN_ROAD.md)) |
| **9. Photorealistic environment** | Scanned firs, pines, ferns and grasses placed by an offline Unreal PCG graph, hierarchical wind, layered ground and asphalt, weathered terrain, a misty roadside landmark. ([notes](docs/PHASE9.md)) |
| **9.1 Silent Hill arrival** | A live 48 s sequence at the town sign: closing fog, autopilot, spline cameras, first rain, narration from a local recording, then back to the wheel. |
| **10. Rainy dusk and the bay** | A fifth mood with motion blur, wet lens and mirror-like road; the utility poles removed, thick verges, road signs; the road extended over a bay into maple woods with old timber houses. ([notes](docs/PHASE10.md)) |

**Acknowledgements and references.**

* All engine, renderer, physics-integration, audio and scene code is original to this project.
  It uses the libraries listed in [section 2](#2-rendering-engine-and-technologies) under their
  own licences.
* Two short tone-mapping functions are adapted from published code and credited in the source:
  * Stephen Hill's ACES fit (via MJP's BakingLab, MIT);
  * Benjamin Wrensch's minimal AgX approximation of Troy Sobotka's AgX.
* Techniques follow published work, cited in the code and in `docs/GRAPHICS_MATH.md`:
  * GPU Gems 1 ch. 1 (Finch, water) and ch. 7 (Pelzer, grass);
  * Karis 2013 (split-sum IBL, light falloff);
  * Lagarde 2012/2013 (box-projected probes, wet surfaces);
  * Jimenez 2014/2016 (bloom, multi-bounce AO);
  * Olsson et al. 2012 (clustered shading);
  * Fernando 2005 (PCSS);
  * the conventions of Filament and the Khronos glTF Sample Viewer.
* Development was assisted by Claude Code (Anthropic) as an AI pair programmer.

## 14. Asset credits and licensing

* **Project code:** the original Smart Villa code, shaders, tools and documentation are released
  under the [MIT License](LICENSE), Copyright (c) 2026 Mohamed Ashraf.
* **Third-party material is not relicensed.** Libraries, adapted snippets, models, textures,
  HDRIs and recordings keep their own licences. See
  [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md), [`docs/ASSETS.md`](docs/ASSETS.md) and
  [`third_party/licenses/`](third_party/licenses/).
* **Assets by source:**

  | Source | Licence |
  |---|---|
  | [Poly Haven](https://polyhaven.com): HDRIs, textures, trees, decor | CC0 |
  | [ambientCG](https://ambientcg.com): marble, travertine, carpet | CC0 |
  | [Khronos glTF-Sample-Assets](https://github.com/KhronosGroup/glTF-Sample-Assets): GlamVelvetSofa, GlassVaseFlowers | CC BY 4.0, attribution in `docs/ASSETS.md` |
  | [BlenderKit](https://www.blenderkit.com): furniture, plants, art, the car model | BlenderKit Royalty Free (some CC0); downloaded by each user, not redistributed |
  | [Freesound](https://freesound.org): V8 recordings by marcelweiss, Galarne and FFKoenigsegg20012017 (CC0), noiseloop (CC BY 3.0), pastori666 (CC BY 4.0) | attribution in `THIRD_PARTY_NOTICES.md` |
* **Not included:**
  * music (each user supplies their own);
  * the design reference photographs used in Phase 3;
  * the Segoe UI font (read from Windows at run time).
* **Trademarks:** Mercedes-Benz and AMG are trademarks of Mercedes-Benz Group AG. The car is a
  third-party 3D model, and this project is not affiliated with or endorsed by them.

## 15. Documentation

| Document | Contents |
|---|---|
| [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) | modules, frame pipeline, design decisions |
| [`docs/GRAPHICS_MATH.md`](docs/GRAPHICS_MATH.md) | transforms, PBR, shadows, IBL, exposure, clustering, water, LOD, sea, lawn, interpolation, engine audio |
| [`docs/ASSETS.md`](docs/ASSETS.md) | every external and authored asset: author, licence, modifications |
| [`docs/MOUNTAIN_ROAD.md`](docs/MOUNTAIN_ROAD.md), [`docs/PHASE9.md`](docs/PHASE9.md), [`docs/PHASE10.md`](docs/PHASE10.md) | the mountain road; the photorealistic environment and its asset pipeline; rainy dusk and the bay |
| [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) | licences and attributions of all third-party material |
