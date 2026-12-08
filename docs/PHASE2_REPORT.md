# Smart Villa: Phase 2 completion report

**Scope.** One modern living room: a visual-quality prototype for the future villa, written
in C++20 with OpenGL 4.5 core + FreeGLUT. Phase 3 (the full villa) has **not** been started
and is waiting for your review.

**Test machine.** Windows 11, NVIDIA GeForce RTX 3060 Laptop GPU (6 GB, driver 621.14), plus
an AMD Radeon integrated GPU; Visual Studio 2026 (v18, toolset v145).

---

## 1. Architecture and directory structure

See `docs/ARCHITECTURE.md` for the details. 47 C++ files (5,179 lines) and 26 GLSL files
(948 lines):

```
src/core      Application (FreeGLUT window/context/callbacks/loop/UI), Input, Log, Paths, Timer
src/render    Renderer (pipeline), Shader, Mesh, Primitives, Texture, Material, ShadowMap,
              Environment (HDRI + sun extraction), IBL, TextOverlay, GL debug utilities, stb
src/scene     SceneNode (TRS hierarchy), Scene, Light, Camera
src/anim      Animator (interactive objects, easing, picking)
src/assets    ModelLoader (Assimp -> nodes + PBR materials)
src/diag      GPU timer queries, frame statistics, RAM/CPU/VRAM sampling
src/showcase  LivingRoomScene: procedural architecture, materials, lights, interactions
shaders/      pbr, prepass, shadow, sky, IBL pre-computation, SSAO, bloom, exposure, tone map, text
tools/        fetch_assets.py, gen_vcxproj.py, blender/inspect_models.py, blender/prepare_jacaranda.py
docs/         ARCHITECTURE, GRAPHICS_MATH, ASSETS, this report
```

## 2. Implemented techniques

**Academic requirements (each one demonstrable live):**

| Requirement | Implementation |
|---|---|
| House from OpenGL primitives, generated in code | `MeshBuilder` boxes, quads, cylinders, discs and pleated curtains. Covers the walls with window/door openings, glazing and mullions, 58 walnut slats, chimney breast and fireplace, skirting, ceiling, roof slab with overhang, 75 terrace pavers, planter wall and lawn. 4,212 procedural triangles. |
| Multiple rooms and furniture | Living room + hallway behind a working door. 10 furniture/plant models (12 instances) + a garden tree. |
| Camera navigation, keyboard movement | First-person WASD + mouse look with collision; orbit camera; free fly; 6 viewpoints with eased flights; Catmull-Rom cinematic tour |
| Translation / rotation / scaling | Sliding glass door (translation), hinged door about its hinge (rotation, via a hierarchical pivot node), curtains (scaling from the wall end) |
| ≥ 2 interactive objects + animation | 4 interactive objects (door, sliding door, 2 curtains) using look-at + E/click or 1/2/3. 3 light groups with fades (L, F), time of day (K), flickering fireplace (animated procedural flame + flickering light). |

**Rendering (all validated in the screenshots in section 4):**

* VAO/VBO/EBO indexed meshes, DSA, std140 UBOs, GLSL 4.50 with `#include`, shader error
  logging mapped to file + line, hot reload, KHR_debug output in Debug builds.
* Perspective projection, hierarchical TRS transforms, normal matrices, frustum culling,
  material-sorted draw list.
* PBR metallic-roughness: Cook-Torrance (GGX, height-correlated Smith, Schlick), albedo,
  roughness, metallic, normal and AO maps, sRGB/linear handling, geometric specular AA.
  Glass (Fresnel-weighted transmission), alpha-tested foliage with translucency, additive
  procedural flame.
* Sun extracted from the HDRI (direction, colour, intensity). 4096² shadow map with
  **PCSS** (contact-hardening soft shadows), Poisson PCF, normal-offset + slope bias, and
  texel snapping. 15 local spot/point lights with Kelvin colour temperatures.
* **IBL** from the licensed HDRI (irradiance + GGX pre-filtered cube + BRDF LUT) **plus two
  interior light probes** rendered from the scene itself (2 bounces, box-projected
  reflections), re-captured automatically when doors, curtains or lights change.
* SSAO with multi-bounce AO and specular occlusion.
* HDR RGBA16F pipeline, automatic eye adaptation, 6-level bloom, AgX/ACES/Reinhard tone
  mapping, vignette, dither.
* **4× MSAA** + 16× anisotropic filtering.
* Exterior: terrace, planter wall, lawn, decimated jacaranda tree, roof overhang, light fog.

## 3. Screenshots

All are real frames rendered by `SmartVilla.exe --capture` (1920×1055 window, Release
build, RTX 3060). They are in `screenshots/phase2/` (comparison images c00, c01, c04 and c08 were later overwritten by a Phase 3 capture run and are no longer available):

| File | View |
|---|---|
| `01_hero_day.png` | Main view: sun through the glazing, marble fireplace wall, seating group |
| `02_fireplace_day.png` | Fireplace, box-projected reflections in the marble and TV |
| `03_garden_view_day.png` | Slat wall, pendant, glazing to the terrace and garden |
| `04_slat_wall_day.png` | Walnut slat wall and LED slot |
| `05_terrace_exterior_day.png` | Exterior: roof overhang, terrace, tree, interior seen through the glass |
| `06_door_and_slider_open.png` | Hinged door rotated open, hallway visible |
| `07_curtains_closed.png` | Curtains scaled closed, sun glowing through the linen |
| `08_hero_blue_hour.png` / `09_…` / `10_…` | Blue hour: downlight scallops on the marble, fire, glowing house |
| `11_hero_night.png` | Night |
| `12_ui_help_and_stats.png` | Help overlay + live per-pass GPU statistics |

## 4. Before/after feature comparisons

Same view and the **same locked exposure** as `c00_reference.png`, with one feature removed:

| File | Removed | What you see |
|---|---|---|
| `c01_no_shadows` | sun shadows | light bleeds through walls and mullions, and the room looks washed out |
| `c02_no_ibl_flat_ambient` | IBL | flat grey ambient: no sky colour, no reflections |
| `c03_no_interior_probes` | interior probes | sky IBL only: the ceiling turns **green** (lit by the lawn) and reflections show the outdoors on interior walls |
| `c04_no_ssao` | SSAO | furniture floats; no contact darkening |
| `c05_no_normal_maps` | normal maps | flat marble, wood and concrete |
| `c06_no_bloom` | bloom | fire and sun patches lose their glow |
| `c07_no_msaa` | MSAA | jagged mullions, slats and chair legs |
| `c08_tonemap_none` / `c09_tonemap_aces` | AgX tone mapping | clipped highlights / ACES' warmer, more saturated look |
| `c10_no_specular` | specular | everything looks matte |
| `c11_all_off_baseline` | all of the above | "classic OpenGL" baseline |
| `d01`–`d07` | debug views | base colour, normals, roughness, AO, sun shadow factor, direct-only, indirect-only |

## 5. Build and runtime test results

| Test | Result |
|---|---|
| Debug x64 **Rebuild** at /W4 | ✅ 0 errors, **0 warnings** |
| Release x64 **Rebuild** at /W4 | ✅ 0 errors, **0 warnings** |
| Release `--capture` (33 shots, every feature toggle, all interactions, 12 probe re-captures) | ✅ 31 PNGs, 0 `glGetError`, 0 debug messages, 0 logged errors (`benchmark/capture_validation.txt`) |
| Debug run with a KHR_debug context (5 s benchmark) | ✅ 0 GL errors, 0 driver debug messages (high/medium) |
| Release 60 s benchmark at 1920×1080 fullscreen | ✅ 0 GL errors, 0 logged errors |
| IBL validation (texels read back and checked for NaN/Inf) | ✅ all finite |

**Bugs found during testing and fixed:**
1. The program first ran on the *integrated AMD* GPU. Fixed by exporting
   `NvOptimusEnablement` / `AmdPowerXpressRequestHighPerformance`.
2. On NVIDIA every frame was black. The HDRI's sun reaches luminance 147,347, above the
   half-float maximum (65,504), so those texels became +Inf, and Inf × 0 produced NaN in the
   IBL. AMD saturated silently. Fixed by clamping to the half-float range before upload, after
   the sun's energy has been extracted. Sampling was also hardened against `sqrt` of tiny
   negative values. I added the NaN/Inf texture validator to catch this class of bug.
3. Wrong camera yaw on two viewpoints and a missing texture map (carpet AO) were corrected.

## 6. Measured performance

`SmartVilla.exe --width 1920 --height 1080 --fullscreen --benchmark 60` (Release, V-Sync off,
cinematic path through all viewpoints, 3 s warm-up excluded, 8,513 frames).
Raw data: `benchmark/benchmark_1920x1080_release_1080p.json` and `_frames.csv`.

| Metric | Value |
|---|---|
| **Average FPS** | **141.9** (target ≥ 60 ✅) |
| 1% low FPS | 78.1 |
| Frame time avg / p50 / p95 / p99 / max | 7.05 / 6.96 / 8.48 / 8.90 / 16.58 ms |
| GPU time per frame (timer queries) | 6.94 ms |
| Draw calls / triangles (last frame) | 111 / 0.12 M (after culling; the scene holds 1.04 M) |
| Process CPU (all cores) | 1.4 % (GPU-bound) |
| Process RAM (private) | 1.76 GB |
| VRAM used (whole GPU, NVX) | 1.58 GB of 6 GB |
| Texture memory (estimate) / render targets | 901 MB / 173 MB |
| **Startup** (window → first frame, Release) | **4.1 s**: models 1.5 s (tree 1.4 s), 71 textures 0.7 s, HDRI 0.3 s, IBL 0.4 s |
| Probe re-capture (2 probes × 2 bounces × 6 faces) | 21–26 ms, only when lighting changes |
| Debug build startup | 37.6 s (unoptimised Assimp parsing the 87 MB tree) |

## 7. Asset sources and licensing

All assets are listed with URL, author, licence and modifications in `docs/ASSETS.md`. The
machine-readable copy is `assets/asset_manifest.json` (20 entries).

* **19 CC0 assets:** Poly Haven (HDRI meadow_2, 5 texture sets, 9 models) and ambientCG
  (4 texture sets).
* **1 CC-BY 4.0 asset:** *Glam Velvet Sofa* by Eric Chadwick, © 2021 Wayfair LLC (Khronos
  sample assets). Attribution is in `docs/ASSETS.md`.
* **Blender:** a scripted, reproducible optimisation of the jacaranda tree
  (3.86 M → 0.90 M triangles, RGBA leaf texture). The original is kept unmodified.
* No paid assets, no Phase 1 assets and no generated images are used.

## 8. NVIDIA profiling results

Nsight Graphics is **not installed**. Following the brief, I did not install it; profiling
uses GL timer queries + `nvidia-smi` + `GL_NVX_gpu_memory_info`.

GPU time per pass, 1080p average (`GL_TIME_ELAPSED` queries):

| Pass | ms | Share |
|---|---|---|
| Main pass (4× MSAA PBR, sky, glass) | 4.35 | 63 % |
| Prepass + SSAO | 1.27 | 18 % |
| Shadow map 4096² | 0.93 | 13 % |
| Bloom | 0.19 | 3 % |
| Tone map | 0.11 | 2 % |
| Exposure | 0.09 | 1 % |
| **Total** | **6.94** | |

`nvidia-smi` sampled every 0.5 s during the benchmark (`benchmark/nvidia_smi_1080p.csv`):
GPU utilisation **100 %** while rendering, graphics clock about 1,380 MHz, at most
1,450 MiB memory, 65 W and 65 °C. The application is GPU-bound and the CPU is almost idle.
The main pass is the place to optimise (see section 9).

## 9. Known limitations

* **Visual**
  * There is no screen-space or ray-traced reflection. Probe reflections are box-projected,
    so they are approximate on furniture.
  * There is no temporal AA, so alpha-tested leaf edges can shimmer slightly in motion.
  * Interior lights do not cast shadows (only the sun does); SSAO and the probes partly
    compensate.
  * One exposure covers the whole frame, so the bright exterior seen from inside on a day
    view clips, as it would in a real photograph.
  * The lawn plane meets the HDRI's photographed horizon with a slight haze band.
  * The sofa's velvet sheen BRDF is not implemented, so its colour is overridden instead.
  * Glass has no refraction.
* **Performance and memory**
  * Textures are uncompressed RGBA8/RG8/R8 (about 900 MB). BC7/BC5 compression would cut
    VRAM and the 1.76 GB process RAM (the NVIDIA driver keeps system copies of textures) by
    about 4×.
  * A probe re-capture costs about 25 ms in a single frame (a small hitch when a door or
    light toggles). It could be spread over several frames.
  * The CPU frame-time minimum (0.1 ms) reflects driver frame queuing with V-Sync off. The GPU
    timer total (6.94 ms) is the reliable per-frame cost.
* **Tooling**
  * No Nsight capture (not installed).
  * The Debug build starts slowly.
  * `assets/` is 453 MB, mostly the original 4k-sourced jacaranda that is kept as the Blender
    source. It can be excluded from a submission ZIP.
  * Windowed captures are 1920×1055 because the taskbar limits the window height; the
    benchmark used true fullscreen 1920×1080.
* **Scope**
  * Collision uses axis-aligned boxes (slightly generous around round furniture).
  * Only the living room and a hallway stub exist, as agreed for Phase 2.

## 10. Exact Visual Studio GUI build and run instructions

1. Open **Visual Studio 2026** → **Open a project or solution** →
   `SmartVilla.sln`.
2. Toolbar: configuration **Release**, platform **x64**.
3. **Build ▸ Build Solution** (Ctrl+Shift+B) → `Build: 1 succeeded, 0 failed`.
4. **Debug ▸ Start Without Debugging** (Ctrl+F5). Press **H** in the window for controls.
5. Optional arguments: **Project ▸ Properties ▸ Debugging ▸ Command Arguments**, for example
   `--width 1920 --height 1080 --fullscreen`, `--capture` or `--benchmark 60`.

Prerequisites (already met on this machine): the "Desktop development with C++" workload, and
vcpkg at `C:\vcpkg` with `freeglut glew glm assimp stb` (x64-windows). Details are in `README.md`.

## 11. Full executable paths

* **Release:** `bin\Release\SmartVilla.exe`
* Debug: `bin\Debug\SmartVilla.exe`

The required DLLs are copied next to each executable. `assets/` and `shaders/` are found
automatically by walking up from the executable's folder.

## 12. Critical readiness assessment

**Ready**
* Every mandatory academic requirement is met and can be demonstrated live (see the key list
  in `README.md`).
* The pipeline is a genuine modern-OpenGL renderer: PBR, HDR, PCSS, IBL with interior
  probes, SSAO, bloom, AgX and MSAA. It is validated with feature on/off screenshots, debug
  views and zero GL errors in both configurations.
* Performance has headroom: 142 FPS at 1080p, more than twice the 60 FPS target. That leaves
  room for a larger villa.
* The engine and the scene are separate, so Phase 3 can add rooms in `src/showcase/` with the
  same architecture, materials, probe and interaction systems.

**Honest gaps compared with "Unity HDRP archviz quality"**
* HDRP adds screen-space/ray-traced reflections and GI, volumetric lighting, TAA/DLSS and
  shadowed local lights. Our results come close in the daylight views, which are dominated by
  the sun and IBL. Night views are visibly simpler (no local-light shadows, no volumetrics).
* Texture compression and incremental probe capture should be done **before** the full villa,
  otherwise memory grows linearly with each room.
* The team should study `docs/GRAPHICS_MATH.md` first. The probe system and PCSS are the two
  parts that need the most explanation in a presentation.

**Recommendation for Phase 3 (after your approval):**
1. Turn the room layout into data-driven room definitions.
2. Add BC7/BC5 texture compression.
3. Spread probe capture across several frames and use one probe per room.
4. Add shadowed spot lights for the main interior fixtures.
5. Optionally add FXAA/TAA for the foliage.

**Phase 2 is complete. Development is stopped here until you review the visual results.**
