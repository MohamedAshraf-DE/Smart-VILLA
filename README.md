# Smart Villa — Phase 4: Photorealistic Polish (OpenGL 4.5 + FreeGLUT)

A real-time architectural visualisation of a complete two-storey luxury villa, written in C++20
with **OpenGL 4.5 core profile + FreeGLUT** only (GLEW loads the OpenGL functions, GLM provides
the math, Assimp imports glTF models, stb decodes images). It builds on the Phase 2 renderer.

The whole building and site are generated in code from primitives:
* white cantilevered volumes, cedar and limestone cladding, panoramic glazing;
* double-height living room, floating oak stair and glass gallery;
* kitchen and dining, two bedrooms, two bathrooms, corridor and garage;
* stepped terrace with an LED-lit pool, terrain, driveway and garden.

Phase 4 replaces the weak secondary objects with professional licensed assets (BlenderKit,
Poly Haven, ambientCG), prepared in Blender by recipe (`tools/blender/prepare_assets.py`):
a Mercedes-AMG GT 63 on the driveway, olive / pine / palm / birch trees with three LODs,
planted beds, instanced lawn grass, a wall-mounted TV above the fireplace (key **T**), and
furnished bedrooms, baths and kitchen. The pool is larger with a vanishing edge, and the water
shader follows GPU Gems 1 ch. 1 (capillary ripples, Fresnel, refraction, absorption, caustics).
The remaining furniture was authored in Blender by script for this project. Every asset is
licensed and credited in `docs/ASSETS.md`.

| Document | Contents |
|---|---|
| `docs/PHASE4_REPORT.md` | Phase 4 completion report: assets, car, pool and water, landscaping, TV, interiors, controls verification, performance, deliverables |
| `docs/PHASE3_REPORT.md` | Phase 3 completion report: requirements → features, fixes, screenshots, performance, limitations, Unity export |
| `docs/PHASE2_REPORT.md` | Phase 2 report (the single living room) |
| `docs/ARCHITECTURE.md` | Modules, frame pipeline, design decisions |
| `docs/GRAPHICS_MATH.md` | The mathematics: transforms, PBR, shadows, IBL, exposure, clustering, white balance |
| `docs/ASSETS.md` | Every external and authored asset, with author, licence and modifications |

---

## 1. Requirements

* Windows 10/11 x64, a GPU with OpenGL 4.5 (tested: NVIDIA RTX 3060 Laptop, driver 621.14).
* Visual Studio 2026 (v18) with the **Desktop development with C++** workload (toolset v145).
* vcpkg in `C:\vcpkg` (classic mode) with these x64-windows packages:

  ```
  C:\vcpkg\vcpkg install freeglut glew glm assimp stb --triplet x64-windows
  ```

  If vcpkg is somewhere else, either set the environment variable `SMARTVILLA_VCPKG` before
  running `python tools/gen_vcxproj.py`, or pass `/p:VcpkgRoot=D:\path\to\vcpkg\` to MSBuild.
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
Use **Release** to look at the villa (about 6 s startup).

Command-line build (equivalent):
```
"C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\amd64\MSBuild.exe" SmartVilla.sln /p:Configuration=Release /p:Platform=x64 /m
```

## 3. Controls (press **F1** in the program)

| Key | Action |
|---|---|
| W A S D | walk (Shift = run, Ctrl = slow); collision with walls and furniture; follows floors, stairs and terrain |
| Right mouse drag, or **M** to capture the mouse | look around |
| Tab | first-person ⇄ orbit camera (orbit: left drag rotate, right drag pan, wheel zoom) |
| N | free-fly without collision (Space up, C down) |
| V / B | fly to the next of 12 viewpoints / cinematic walkthrough |
| **E** or left click while looking at it | use the door, slider, garage door or curtains in front of you |
| 1 2 3 | entrance pivot door (**rotation**) / dining sliders (**translation**) / curtains (**scaling**) |
| 4 5 6 | garage door (rotation + lift) / balcony slider / bedroom door |
| T | living-room TV on / off (or look at it and press E) |
| H or F1 | show / hide the controls panel (shown at start) |
| L O P F | interior / exterior / pool lights, fireplace (all fade) |
| K | time of day: afternoon → sunset → blue hour → night (4 s blended transition) |
| Q | quality preset: Low / Medium / High / Ultra |
| F2 | performance overlay (FPS, per-pass GPU times, draw calls, RAM, VRAM) |
| F3 F4 F5 F6 F7 F8 | shadows / SSAO / image-based light / interior probes / bloom / normal maps |
| F9 / F10 | tone mapper (AgX, ACES, Reinhard, none) / MSAA |
| ` then G | developer mode, then debug views (albedo, normals, roughness, AO, light complexity, ...) |
| X, + / − | auto exposure on/off, exposure compensation |
| R / F12 / F11 / Esc | reload shaders / screenshot / fullscreen / quit |

## 4. Automated modes

```
SmartVilla.exe --capture [--only TEXT]         # every viewpoint in every day phase + comparisons -> screenshots/phase4/
SmartVilla.exe --look "ex,ey,ez;tx,ty,tz;fov;day|sunset|bluehour|night;name[;tv,garage]"
                                               # one shot from an exact camera (repeatable) -> screenshots/phase4/name.png
SmartVilla.exe --keytest                       # controls check: keys fed through the GLUT keyboard callbacks,
                                               # state logged + frames in screenshots/phase4/keytest/
SmartVilla.exe --fullscreen --width 1920 --height 1080 --benchmark 80 --label final [--quality high]
                                               # cinematic walkthrough, V-Sync off; JSON + CSV in benchmark/
SmartVilla.exe --benchmark 5 --view 0          # same statistics for one fixed viewpoint (profiling)
SmartVilla.exe --fullscreen --width 1920 --height 1080 --record DIR
                                               # offline walkthrough, day to night, 30 fps JPEG frames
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
src/core/                    application, GLUT callbacks, input, logging, paths, timer
src/render/                  renderer, shaders, meshes, primitives, textures, materials, IBL, shadows, text overlay
src/scene/                   scene graph (TRS transforms), lights, camera, scene container
src/anim/                    animated interactive objects (door, sliding door, curtains)
src/assets/                  glTF/GLB model loading (Assimp) -> meshes + PBR materials
src/diag/                    GPU timer queries, frame-time statistics, RAM/CPU/VRAM sampling
src/showcase/                the procedural villa: ArchKit (architectural primitives), Villa* builders, Phase 2 room
shaders/                     GLSL 4.50 (shared code in shaders/common/)
assets/                      textures, HDRI, models + asset_manifest.json (licences)
tools/                       asset download, project generation, Blender scripts
screenshots/phase2|phase3/  benchmark/  logs/  export/   generated output
deliverables/                walkthrough video, comparison sheets
docs/                        documentation
```
