# Architecture

## 1. Design goals

* **Only OpenGL + FreeGLUT.** FreeGLUT creates the window and an OpenGL 4.5 *core profile*
  context and delivers input events. Everything else is our own code on top of the GL API.
  There is no engine.
* **Modern GL.** Only shaders, buffers and framebuffers are used, with no fixed-function calls.
  Direct State Access (`glCreate*`, `glNamed*`, `glTexture*`) is used throughout.
* **Every module is small enough to explain in a presentation.** Each header begins with a
  comment that explains what the module does and why.
* **Built to grow into the full villa.** The scene description (`showcase/`) is kept separate
  from the engine (`core/ render/ scene/ anim/ assets/ diag/`), so Phase 3 adds rooms without
  touching the renderer.

## 2. Modules

| Module | Files | Responsibility |
|---|---|---|
| Application / input | `core/Application`, `core/Input.h`, `main.cpp` | FreeGLUT window, context (4.5 core, debug flag in Debug builds), callbacks, main loop, key bindings (virtual-key codes, layout independent), UI overlay, prompts and Smart Home panel, `--capture`, `--look`, `--keytest`, `--record` and `--benchmark [--drive]` modes |
| Support | `core/Log`, `core/Paths`, `core/Timer.h`, `core/Progress.h` | console + file log with an error counter, project-root discovery, high-resolution timer; start-up progress reports that drive the loading screen (Phase 5) |
| Physics (Phase 5) | `physics/PhysicsWorld` | Jolt Physics behind a pimpl, in GLM types: static compound of collider boxes, terrain height fields, kinematic door / gate bodies, `CharacterVirtual` walker, `VehicleConstraint` car |
| Audio (Phase 5) | `audio/Audio` | WinMM `waveOut` mixer: door, drawer and switch sounds, looping water and engine sound with distance gain |
| GL utilities | `render/GL` | GLEW include order, KHR_debug callback, `glGetError` checks |
| Shaders | `render/Shader`, `shaders/` | loads GLSL, resolves `#include`, injects `#define`s, maps error lines back to files, hot reload (R), uniform-location cache |
| Meshes / primitives | `render/Mesh`, `render/Primitives` | VAO + VBO + EBO per mesh (indexed triangles, 48-byte vertex: position, normal, uv, tangent+handedness), AABBs; `MeshBuilder` creates quads, boxes with world-metre UVs, cylinders, spheres, discs, pleated curtains |
| Materials | `render/Material.h` | metallic-roughness PBR parameters and maps, UV transform, alpha mode (opaque, mask, glass, additive), shading model (standard, foliage, flame) |
| Textures | `render/Texture` | cache; multi-threaded JPEG/PNG decode (`std::execution::par`), then upload on the GL thread; sRGB for colour, linear for data, RG8 for normal maps; mipmaps; 16× anisotropic filtering |
| Lighting | `scene/Light`, `render/ShadowMap`, `render/Environment`, `render/IBL` | sun + spot/point lights, PCSS shadow map, HDRI loading with sun extraction, IBL pre-computation |
| Camera | `scene/Camera` | first person (collision), orbit, eased fly-to, Catmull-Rom cinematic path |
| Scene / transforms | `scene/SceneNode`, `scene/Scene` | hierarchical TRS scene graph, light groups with fades, probe volumes, colliders, bookmarks |
| Asset loading | `assets/ModelLoader` | Assimp → scene-node hierarchy + PBR materials (glTF metallic-roughness, embedded GLB textures) |
| Animation / timing | `anim/Animator` | interactive objects with eased, time-based state; ray picking |
| Diagnostics | `diag/Profiler` | GPU timer queries per pass (no stalls: 4-frame ring), frame-time percentiles, RAM / CPU / VRAM |
| Renderer | `render/Renderer` | frame pipeline below |
| Showcase (Phase 3) | `showcase/ArchKit`, `showcase/VillaScene`, `VillaArchitecture`, `VillaInterior`, `VillaSite`, `VillaInternal.h` | `ArchKit`: architectural primitives built on `MeshBuilder` (walls with openings, tiled floors on a paving grid, glazing with mullions, glass balustrades, straight stairs), collision and walkable surfaces. The villa builders: structure, interior millwork + furniture + lighting, site (terrain, terrace, pool, garden, driveway, garage). `VillaScene`: materials, day phases, probes, viewpoints, tour, layout export |
| Showcase (Phase 5) | `showcase/VillaWorld`, `VillaInteractive`, `Car` | `VillaWorld`: FastNoise2 landscape rings, coast and sea, loop road, boundary and gates, roof terrace. `VillaInteractive`: hinged doors and cabinet fronts, drawers, water streams, switches. `Car`: binds the imported car's wheel and calliper nodes to the Jolt vehicle, cameras, lamps, enter / exit, autopilot input |
| Showcase (Phase 2) | `showcase/LivingRoomScene` | the Phase 2 living room; still compiled as a reference, not loaded |
| UI | `render/TextOverlay` | stb_truetype font atlas + one batched draw call. FreeGLUT's bitmap fonts need the legacy pipeline, so they can't be used |

## 3. Frame pipeline (`Renderer::render`, Phase 3)

```
 Scene update (camera + ground following, animations, light fades, day-phase blend)   CPU, dt-based
   │
 1 Shadows           sun: 2 cascades (near: rooms around the camera, far: the whole site), cached:
                     re-rendered only when a caster or the sun moves (hash of transforms);
                     spot lights: 4096² atlas of 16 tiles (1024²), also cached
 2 Light probes      11 room probes (cube-map arrays, max 16): 3 bounces at start, then a few
                     faces per frame while lighting changes (fades, doors, day phase)
 3 Light culling     compute shader: 64 px tiles × 24 log depth slices, max 64 lights per
                     cluster, from up to 256 lights
 4 Prepass + SSAO    depth, view normals and motion (single sample) for SSAO, SSR, water and TAA
 5 Main pass         4× MSAA RGBA16F: depth-only pre-pass into the MSAA target, then opaque PBR
                     with depth test LEQUAL (each sample shaded once) → sky → transparent
                     (glass, water: dual-source blending, back to front) → resolve
 6 Temporal resolve  scene-linear HDR and signed view depth in a mip chain shared with next frame's SSR
 7 Exposure          128-bin log-luminance histogram, percentile mean, per-phase clamps,
                     exponential adaptation in EV/s
 8 Bloom             6-level progressive down/up-sample
 9 Tone map          exposure, AgX, per-phase grade (tint, contrast, saturation), sRGB, dither
10 Overlay + present text UI, blit, swap
```

Draws are instanced: items with the same mesh and material are merged and their world
matrices passed in a shader storage buffer. Imported vegetation and hedges have three
levels of detail chosen by camera distance (`SceneNode::lodMin/lodMax`), scaled by the
quality preset's LOD bias.

### Phase 2 pipeline (for comparison)
One sun shadow map, 2 probes × 2 bounces, ≤ 32 lights in a uniform buffer, mip-chain average
exposure, no depth pre-pass in the main target.

Uniform data is uploaded once per frame in two std140 **uniform buffer objects**:
binding 0 holds the camera and feature switches, binding 1 holds the sun and up to 32 local
lights. Every shader reads the same structures from `shaders/common/frame.glsl`. Textures use
fixed units (0–5 material maps, 6–7 shadow, 8 SSAO, 9 BRDF LUT, 10–11 sky IBL, 12–15 probes)
declared with `layout(binding = N)`, so the C++ code never has to look up sampler uniforms.

### Draw list
Each frame the scene graph is flattened into draw items carrying the world matrix, the normal
matrix (inverse transpose) and world AABBs. Items outside the view frustum are culled (the
same test is used for each cube face during probe capture). Opaque items are sorted by
material to reduce state changes. Transparent items are sorted back to front.

## 4. Scene graph and transforms

`SceneNode` stores a local **T·R·S** transform (translation vector, rotation quaternion, scale
vector) and its children. `updateWorld(parent)` computes `world = parent × T × R × S`
recursively. Consequences used in the project:

* The **hinged door** is a child of a *hinge* node placed on the hinge axis. Rotating the
  hinge (`rotation = angleAxis(−95° · e, Y)`) swings the leaf about its edge, not its centre.
* The **sliding door** animates `position.x` (translation).
* The **curtains** have their pivot at the wall end and animate `scale.x` (scaling), so the
  fabric gathers towards the corner.
* Imported models are wrapped in a placement node (position, yaw, uniform scale). Instancing
  reuses meshes and materials, as with the three plants (`SceneNode::clone`).

## 5. Interaction and timing

All motion uses the real frame delta time from `QueryPerformanceCounter` (via
`std::chrono::steady_clock`). Walking speed, mouse look, door opening, light fades and the
cinematic path therefore behave the same at 60 FPS and at 140 FPS. Interactive objects store a
normalised state `t ∈ [0,1]` that moves toward its target at `1/duration` per second. A
smoothstep easing turns `t` into motion, and `apply()` writes it into the node's transform.
Picking casts a ray from the eye along the view direction against each object's AABB (slab
test) within 3.5 m. When a door opens, its collider is disabled, so the camera can walk
through the doorway.

## 6. Key decisions

| Decision | Reason |
|---|---|
| Forward renderer + MSAA, not deferred | Glass, water and additive flames are easy in forward rendering, and MSAA gives clean edges on thin mullions, slats and balustrades. Phase 3's 101 lights are handled by clustered culling instead of a G-buffer. |
| Depth pre-pass in the MSAA target (Phase 3) | Hedges, trees and furnished rooms overdraw heavily; without it the PBR shader ran several times per sample. Measured: main pass 16.0 → 8.6 ms in the garden view at 1080p. Alpha-to-coverage leaves write the same sample mask in both passes (`prepass.frag`), and `invariant gl_Position` guarantees identical depth. |
| Light colours white-balanced to 3400 K (Phase 3) | `kelvinToRGB` is raw chromaticity; at 2700–2900 K every lamp-lit room rendered saturated orange, like an uncorrected camera. Artificial lights are expressed relative to a 3400 K white point; sky and sun are unchanged. |
| Sky HDRIs calibrated to one scale (Phase 3) | The four Poly Haven skies are each normalised for display; metered, the night sky was as bright as the afternoon. Per-phase sky intensity (day 1, sunset 0.22, blue hour 0.025, night 0.009) restores the real ratios, so night is dark and the lamps dominate. |
| Single-sample depth/normal prepass | Input of SSAO, contact shadows, SSR and water refraction, while shading stays forward |
| HDR (RGBA16F) + tone mapping | Sunlight is ~10⁴ times brighter than the room's shadowed areas, and only HDR + exposure can show both |
| Sun extracted from the HDRI | One coherent sky: the sun's direction, colour and intensity come from the photograph itself, and that energy is removed from the IBL so it isn't counted twice |
| Interior light probes | Without them every surface sees the sky, which turns the ceiling green from the lawn (see screenshot `c03`). Re-captured automatically when lights, doors or curtains change. |
| Procedural architecture | Required by the brief. It also gives exact metric UVs, so textures keep real-world scale on every wall. |
| GLB/glTF via Assimp | glTF is the standard PBR interchange format and maps 1:1 onto our metallic-roughness material |
| vcpkg auto-link disabled | Only freeglut, glew, assimp, Jolt, meshoptimizer, FastNoise2 (vendored), winmm, opengl32 and psapi are linked. No other library in the shared vcpkg tree (e.g. GLFW) can slip in. |
| `NvOptimusEnablement` export | On hybrid-GPU laptops Windows would otherwise run the program on the integrated GPU |
| Generated `.vcxproj` | `tools/gen_vcxproj.py` keeps the project in sync with the source tree. The result is a normal VS project. |
| Jolt for all collision (Phase 5) | Phase 4's camera-vs-box collision could not stop the player at a moving door. With doors as kinematic bodies and the player as a `CharacterVirtual`, a closing door pushes and a closed one blocks, and the same world drives the car. The animation stays the source of truth; physics follows it. |
| Static/dynamic shadow cache (Phase 5) | A driving car changes the shadow caster set every frame. Static casters are rendered once into a second depth array, copied each frame (`glCopyImageSubData`), and only dynamic casters are drawn on top (GRAPHICS_MATH section 23). |
| Loading screen in the main thread (Phase 5) | GL objects must be created on the context's thread, so the build stays single-threaded and reports progress instead. Each report redraws the screen and pumps window messages at most every 50 ms, which keeps Windows from flagging the window "Not Responding". |
| FastNoise2 via its C API (Phase 5) | The C++ API needs FastSIMD's headers; the C API needs only `include/`, so the vendored tree stays small. |
| Grass built in the vertex shader (Phase 6) | One shared blade-tile mesh, instanced over the lawn through the normal batching path, and a material flag (`grassBlades` → `uFade.w = 1`) that switches `pbr.vert` to building blades. The prepass, shadows, culling and LODs need no new code path. The turf / height map (unit 22) is the only new GPU resource. GRAPHICS_MATH section 27. |
| No new renderer stages for audio or physics (Phase 6) | The sampled engine runs inside the existing waveOut mixer thread (`EngineSound::render`), and falls back to the Phase 5 synthesiser if the loops are missing. Interpolation, the gearbox and the obstruction test sit inside `PhysicsWorld`, so the rest of the app is unchanged. |
| NaN guard at the end of `pbr.frag` (Phase 6) | The HDR target feeds the next frame (SSR, refraction, bloom), so one NaN pixel blackens glossy surfaces scene-wide within frames. Clamping to 0 costs one compare (GRAPHICS_MATH section 28). |
| Not adopted after evaluation (Phase 6) | NVTT / BC7 recompression: textures are already block-compressed at load (BC1/BC3 sRGB colour, BC5 normals, BC4 roughness / AO / masks), mipmapped and filtered 16x anisotropic, in 526 MB of a 6 GB GPU. BC7 would mainly sharpen colour gradients, but needs an extra tool and an offline cache; no visible gain was found in the close-ups. Nsight: GL timer queries per pass (F2) were enough to find the regressions. Substance Sampler: not free. CUDA / OptiX / AMD CACAO: no demonstrated need; the existing SSAO plus contact shadows were kept. |
