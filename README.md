# Smart Villa — Phase 7: Final Immersive Experience (OpenGL 4.5 + FreeGLUT)

A real-time architectural visualisation of a two-storey luxury villa on a coastal estate. It is
written in C++20 with **OpenGL 4.5 core profile + FreeGLUT**:
* GLEW loads the OpenGL functions, GLM provides the maths and stb decodes images;
* Assimp imports glTF models;
* Jolt Physics simulates walking, doors and the car;
* meshoptimizer builds the far LODs, and FastNoise2 generates the landscape.

The renderer is the project's own, extended since Phase 2.

The building, site, boundary, road and coast are generated in code; furniture, vegetation and
the car are licensed assets (see `docs/ASSETS.md`).

**Phase 7** makes it an experience (details in `docs/PHASE7_REPORT.md`):

* **You wake up in the master bedroom.** The program opens fullscreen at the display's native
  resolution, with eyes closed, on the bed. The eyes blink open, you sit up, swing your legs
  out and stand beside the bed (about 7 s; Space, Enter, E, a movement key or a click skips).
  It always renders at Ultra quality; the quality presets and their key are gone.
* **The bedside clock radio plays** John Denver's *Take Me Home, Country Roads* from 1:42. It
  is heard from the nightstand: spatial, quieter and duller outside the room. **E** at the
  radio (or the Smart Home panel) switches it on and off.
* **A car stereo.** While driving, **1 2 3 4** play the four songs in the `Music` folder
  (John Denver from 1:42, ABD from 1:27, the others from the start), cross-faded, and **M**
  pauses and resumes. A small line above the dashboard shows the song, play / pause state
  and time. The engine, tyres and wind duck by ~4.5 dB under the music. The music is clear
  in the driver's seat and muffled from the chase camera.
  The songs are your own local files. They are decoded at run time by Windows Media
  Foundation, seeking to the start time without ever modifying the files. `Music/` is
  git-ignored and never redistributed.
* **Rain (Q).** Falling streaks blow with the wind and slant with your own motion, with rain
  sound. Exposed ground, terraces and roofs get wet and glossy, with puddles and ripple rings;
  the pool and sea ripple. The sky goes overcast and the sun fades. Rain never falls indoors
  or in the garage, and the weather eases in and out.

**Phase 6** polished Phase 5 without redesigning it (details in `docs/PHASE6_REPORT.md`):

* **The lawn.** Procedural grass blades after GPU Gems ch. 7 (576 blades/m², 1/d² density
  falloff over three LODs, so there is no visible circle). Wind gusts roll across the lawn, the
  blades bend away from your feet and the car's wheels, and the mowing stripes continue past
  the last blade.
* **The AMG GT 63 feels and sounds right.** Render interpolation removes the 60 Hz judder
  (28.7 → 0.42 mm RMS). A 9-speed MCT-style gearbox with traction control. Engine sound is
  built from a CC0 V8 recording: four pitch-flattened loops crossfaded by rpm and load.
* **The garage door has a safety edge.** It never lifts or drags the car; closed onto the
  car, it stops and reopens.
* **Fixes.** The living-room TV switches on from its own prompt. The bath gains a tub filler
  and a brushed-metal drain. A floating book and towels sit on their supports. Marble is honed
  (was wet-looking), the driveway concrete is even, and cached shadows stay cached when the
  car is parked.

Phase 5 added:

* **A drivable Mercedes-AMG GT 63** (Jolt vehicle: AWD, gearbox, suspension). You walk to
  it, get in, open the gate with the remote, drive the loop road, park and get out. It has
  chase and driver's-seat cameras, head and brake lamps, and engine sound.
* **A smart home.** Every door, slider, curtain, the garage, the gate and the pedestrian gate
  animate with physical collision; you can't walk through a closed door. There are room
  lighting circuits with wall switches, fridge, pantry, drawers, oven, hob, kitchen tap and two
  rain showers. Context prompts ("[E] Open Bedroom door") and a Smart Home panel (**U**) cover
  them all.
* **A coastal environment.** FastNoise2 landscape, coastline and beach, an animated sea with
  sun glint, distant hills and neighbouring villas, a street-lit loop road with kerbs, a
  driveway and a continuous boundary.
* **A roof terrace** reached by a second stair flight: pergola lounge, bar, loungers, dining,
  planters, glass balustrade and its own lighting circuit.
* **A start-up loading screen** with progress, a static/dynamic shadow cache, far LODs, and a
  driving benchmark.

| Document | Contents |
|---|---|
| `docs/PHASE7_REPORT.md` | Phase 7 report: Ultra-only fullscreen start, wake-up sequence, bedside radio, car stereo and mixing, rain, verification |
| `docs/PHASE6_REPORT.md` | Phase 6 completion report: lawn, materials, car stability, gearbox and engine audio, garage door, fixes, before/after, performance, limitations |
| `docs/PHASE5_REPORT.md` | Phase 5 completion report: physics, doors, smart home, car, coast and road, rooftop, performance, requirements map |
| `docs/PHASE4_REPORT.md` | Phase 4 completion report: assets, car, pool and water, landscaping, TV, interiors, controls verification, performance, deliverables |
| `docs/PHASE3_REPORT.md` | Phase 3 completion report: requirements → features, fixes, screenshots, performance, limitations, Unity export |
| `docs/PHASE2_REPORT.md` | Phase 2 report (the single living room) |
| `docs/ARCHITECTURE.md` | Modules, frame pipeline, design decisions |
| `docs/GRAPHICS_MATH.md` | The mathematics: transforms, PBR, shadows, IBL, exposure, clustering, white balance; Phase 5: wheel transforms, world height / road SDF, far LOD, shadow cache, sea, autopilot (sections 20-26); Phase 6: lawn blades, NaN guard, shadow hash, interpolation, garage safety edge, engine audio (27-32) |
| `docs/ASSETS.md` | Every external and authored asset, with author, licence and modifications |

---

## 1. Requirements

* Windows 10/11 x64, a GPU with OpenGL 4.5 (tested: NVIDIA RTX 3060 Laptop, driver 621.14).
* Visual Studio 2026 (v18) with the **Desktop development with C++** workload (toolset v145).
* vcpkg in `C:\vcpkg` (classic mode) with these x64-windows packages:

  ```
  C:\vcpkg\vcpkg install freeglut glew glm assimp stb joltphysics meshoptimizer --triplet x64-windows
  ```

  If vcpkg is somewhere else, either set the environment variable `SMARTVILLA_VCPKG` before
  running `python tools/gen_vcxproj.py`, or pass `/p:VcpkgRoot=D:\path\to\vcpkg\` to MSBuild.
* FastNoise2 is vendored in `third_party/FastNoise2` (headers + static libs built from the
  pinned v1.1.1 source; rebuild with `tools/build_fastnoise2.sh`). Licences: `third_party/licenses/`.
* The `assets/` folder (already downloaded). To fetch it again: `python tools/fetch_assets.py`.
  The Blender-derived assets are then rebuilt with Blender 5.2 (background mode):
  `blender -b --factory-startup --python tools/blender/prepare_vegetation.py -- .` (tree LODs) and
  `blender -b --factory-startup --python tools/blender/author_furniture.py -- .` (authored furniture).

## 2. Build and run in the Visual Studio GUI

1. Start **Visual Studio 2026**. Choose **Open a project or solution** and select
   `SmartVilla.sln`.
2. In the toolbar, set the configuration box to **Release** (or **Debug**) and the platform
   box to **x64**.
3. Select **Build ▸ Build Solution** (Ctrl+Shift+B). The Output window should end with
   `========== Build: 1 succeeded, 0 failed ==========`. vcpkg copies the required DLLs
   (freeglut, glew32, assimp and its zlib/minizip/pugixml/poly2tri dependencies) next to the
   executable automatically.
4. Select **Debug ▸ Start Without Debugging** (Ctrl+F5) or **Start Debugging** (F5).
   The working directory is preset to the solution folder. The program also finds `assets/`
   and `shaders/` by itself, so `bin\Release\SmartVilla.exe` can be started by double-click.
5. Optional command-line arguments: **Project ▸ Properties ▸ Configuration Properties ▸
   Debugging ▸ Command Arguments** (for example `--width 1920 --height 1080 --fullscreen`).

Executables:

* Release: `bin\Release\SmartVilla.exe`
* Debug:   `bin\Debug\SmartVilla.exe`

The Debug build creates a KHR_debug context, so every driver error or warning is logged.
Its startup is slow because unoptimised Assimp parses the 2.2M imported triangles.
Use **Release** to look at the villa (about 8 s startup behind a loading screen; Debug takes about a minute).

Command-line build (equivalent):
```
"C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\amd64\MSBuild.exe" SmartVilla.sln /p:Configuration=Release /p:Platform=x64 /m
```

## 3. Controls (press **H** or **F1** in the program)

The keys work on any keyboard layout (English, Arabic, ...): they are read by physical position.

| Key | Action |
|---|---|
| W A S D | walk (Shift = run, Ctrl = slow); you collide with walls, furniture and closed doors (Jolt character); stairs and terrain are followed |
| mouse drag, arrow keys, or **M** to capture the mouse | look around |
| at start-up: Space, Enter, E, W A S D, an arrow or a click | skip the wake-up sequence |
| **E** or left click | what the prompt shows: open / close a door, slider, drawer, fridge, curtains, the gate; switch lights, TV, the bedside radio, oven, hob, tap or shower |
| **U** | Smart Home panel: every room's lights and devices (↑ ↓ select, Enter or click toggles) |
| **E** at the car's driver door | get in; **E** again (stopped) gets out |
| **R** | remote: opens / closes the main gate (or the garage, whichever is nearer) |
| while driving: W / S, A / D, Space | throttle / brake then reverse, steer, hand brake |
| while driving: C, L | chase ⇄ driver's-seat camera, headlights |
| while driving: 1 2 3 4, M | music: play song 1-4 (each from its start time), music on / off (pause keeps the position) |
| Tab, N | orbit camera; free fly without collision (Space up, C down) |
| V / B | next of 12 viewpoints / cinematic walkthrough |
| 1 2 3 4 5 6 (on foot) | entrance pivot / dining sliders / curtains / garage / balcony slider / bedroom door |
| K | time of day: afternoon → sunset → blue hour → night (blended transition) |
| L O P F T | all interior lights / exterior / pool / fireplace / TV |
| Q | rain on / off (eases in and out; surfaces dry over about a minute) |
| F2 | performance overlay (FPS, per-pass GPU times, draw calls, RAM, VRAM) |
| F3 F4 F5 F6 F7 F8 | shadows / SSAO / image-based light / interior probes / bloom / normal maps |
| F9 / F10 | tone mapper / MSAA |
| ` then G or R | developer mode, then debug views / reload shaders |
| X, + / − | auto exposure on/off, exposure compensation |
| H or F1 / F11 / F12 / Esc | controls panel / leave or re-enter fullscreen / screenshot / quit |

## 4. Automated modes

```
SmartVilla.exe --capture [--only TEXT]         # every viewpoint in every day phase + comparisons -> screenshots/phase4/
SmartVilla.exe --look "ex,ey,ez;tx,ty,tz;fov;day|sunset|bluehour|night;name[;fridgeL,oven,shower,rain,...]"
                                               # one shot from an exact camera (repeatable) -> screenshots/phase4/name.png
                                               # ('rain' = full rain on soaked surfaces)
SmartVilla.exe --look "wake;T;;day;name"       # the wake-up camera at T seconds, with the eyelids (no eyelids if name contains 'nolid')
SmartVilla.exe --music-test out.wav            # the music decks offline (start times, cross-fade, pause, radio) -> WAV + log
SmartVilla.exe --windowed                      # interactive session in a window instead of fullscreen
SmartVilla.exe --keytest                       # controls check (doors, panel, get in, gate, drive, brake, get out):
                                               # keys fed through the GLUT keyboard callbacks,
                                               # state logged + frames in screenshots/phase4/keytest/
SmartVilla.exe --fullscreen --width 1920 --height 1080 --benchmark 80 --label final
                                               # cinematic walkthrough, V-Sync off; JSON + CSV in benchmark/
SmartVilla.exe --benchmark 5 --view 0          # same statistics for one fixed viewpoint (profiling)
SmartVilla.exe --width 1920 --height 1080 --benchmark 60 --drive --label drive
                                               # driving benchmark: the car laps the loop road on autopilot
SmartVilla.exe --fullscreen --width 1920 --height 1080 --record DIR
                                               # offline walkthrough (house, roof terrace, coast; day to blue hour), 30 fps JPEG frames
SmartVilla.exe --width 1920 --height 1080 --record DIR --drive
                                               # offline driving demo at sunset: gate remote, then the loop road on autopilot
                                               # (the engine sound is written to DIR/engine.wav and muxed by encode_video.py)
SmartVilla.exe --width 1920 --height 1080 --record DIR --garage
                                               # offline garage demo: drive in, park, close, reopen, close onto the car, reverse out
SmartVilla.exe --garage [--no-interp]          # the same garage sequence as a test: logs car displacement while the door
                                               # moves, obstruction stops and judder (RMS 2nd difference); --no-interp = Phase 5 judder
SmartVilla.exe --engine-sweep out.wav          # renders a scripted engine sweep (idle, blips, full-throttle pull, overrun) to WAV
blender -b --factory-startup --python tools/blender/encode_video.py -- DIR deliverables/walkthrough.mp4 30
blender -b --factory-startup --python tools/blender/validate_layout.py -- .
                                               # floating / clash / overlap checks + top-down plan (export/)
SmartVilla.exe --gldebug                       # debug context in a Release build
```

Every start writes `export/villa_layout.json`, which lists:
* model placements, with world bounds;
* lights, probes, walkable surfaces, colliders and procedural boxes;
* a terrain height grid and the viewpoints.

This is the placement data for rebuilding the villa in Unity HDRP.

## 5. Folder structure

```
SmartVilla.sln               solution (Debug|x64, Release|x64)
SmartVilla/                  SmartVilla.vcxproj (+ .filters), generated by tools/gen_vcxproj.py
src/core/                    application, GLUT callbacks, input, logging, paths, timer, loading progress
src/render/                  renderer, shaders, meshes, primitives, textures, materials, IBL, shadows, text overlay
src/scene/                   scene graph (TRS transforms), lights, camera, scene container
src/anim/                    interactive objects (doors, sliders, curtains, drawers, switches, water)
src/physics/                 Jolt world: static collision, height fields, kinematic doors, character, vehicle
src/audio/                   feedback sounds, water, sampled AMG engine layers (EngineSound) (Windows waveOut)
src/assets/                  glTF/GLB model loading (Assimp) -> meshes + PBR materials
src/diag/                    GPU timer queries, frame-time statistics, RAM/CPU/VRAM sampling
src/showcase/                the procedural villa: ArchKit, Villa* builders (VillaWorld = coast, road, boundary,
                             roof terrace; VillaInteractive = doors and appliances), Car (driving controller)
shaders/                     GLSL 4.50 (shared code in shaders/common/)
assets/                      textures, HDRI, models + asset_manifest.json (licences); assets/audio = engine loops (tracked)
tools/                       asset download, project generation, Blender scripts, FastNoise2 build
third_party/                 FastNoise2 (vendored build) and the Phase 5 library licences
screenshots/phase2|phase3/  benchmark/  logs/  export/   generated output
deliverables/                walkthrough and driving videos (git-ignored), comparison and showcase sheets
docs/                        documentation
```
