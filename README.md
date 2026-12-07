# Smart Villa — Phase 2: Modern OpenGL Graphics Foundation

A real-time architectural visualisation of one modern living room (the first room of the future
Smart Villa), written in C++20 with **OpenGL 4.5 core profile + FreeGLUT** only (GLEW loads the
OpenGL functions, GLM provides the math, Assimp imports furniture, stb decodes images).

The architecture is generated in code: floor slab, walls with openings, glazing, ceiling,
roof overhang, slat wall, marble chimney breast, fireplace, terrace and lawn. Furniture, plants
and the garden tree are licensed CC0/CC-BY models (see `docs/ASSETS.md`).

| Document | Contents |
|---|---|
| `docs/PHASE2_REPORT.md` | Completion report: results, screenshots, measurements, limitations |
| `docs/ARCHITECTURE.md` | Modules, frame pipeline, data flow, design decisions |
| `docs/GRAPHICS_MATH.md` | The mathematics: transforms, PBR, shadows, IBL, tone mapping |
| `docs/ASSETS.md` | Every external asset, with author, licence and modifications |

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
  The optimised tree is then rebuilt with Blender:
  `blender -b --python tools/blender/prepare_jacaranda.py`.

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
Its startup is slow (about 35 s) because unoptimised Assimp parses the 900k-triangle tree.
Use **Release** to look at the scene (about 4 s startup).

Command-line build (equivalent):
```
"C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\amd64\MSBuild.exe" SmartVilla.sln /p:Configuration=Release /p:Platform=x64 /m
```

## 3. Controls (press **H** in the program)

| Key | Action |
|---|---|
| W A S D | walk (Shift = run, Ctrl = slow); collision with walls and furniture |
| Right mouse drag, or **M** to capture the mouse | look around |
| Tab | first-person ⇄ orbit camera (orbit: left drag rotate, right drag pan, wheel zoom) |
| N | free-fly without collision (Space up, C down) |
| V / B | fly to the next viewpoint / cinematic tour (Catmull-Rom path) |
| **E** or left click while looking at it | open/close the door, sliding glass door or curtains |
| 1 / 2 / 3 | hinged door (**rotation**) / sliding glass (**translation**) / curtains (**scaling**) |
| L / F | interior lights / fireplace (fade in/out) |
| K | time of day: Day → Blue hour → Night |
| F2 | performance overlay (FPS, per-pass GPU times, draw calls, RAM, VRAM) |
| F3 F4 F5 F6 F7 F8 | shadows / SSAO / image-based light / interior probes / bloom / normal maps |
| F9 / F10 | tone mapper (AgX, ACES, Reinhard, none) / MSAA |
| G | debug views (albedo, normals, roughness, metallic, AO, direct, indirect, shadow) |
| X, + / − | auto exposure on/off, exposure compensation |
| R / F12 / F11 / Esc | reload shaders / screenshot to `screenshots/` / fullscreen / quit |

## 4. Automated modes

```
SmartVilla.exe --capture                       # renders every view + feature comparison to screenshots/, then exits
SmartVilla.exe --width 1920 --height 1080 --fullscreen --benchmark 60 --label release_1080p
                                               # 60 s cinematic fly-through, V-Sync off; JSON + CSV in benchmark/
SmartVilla.exe --gldebug                       # debug context in a Release build
```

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
src/showcase/                the procedural living room (architecture, materials, lights, cameras)
shaders/                     GLSL 4.50 (shared code in shaders/common/)
assets/                      textures, HDRI, models + asset_manifest.json (licences)
tools/                       asset download, project generation, Blender scripts
screenshots/  benchmark/  logs/   generated output
docs/                        documentation
```
