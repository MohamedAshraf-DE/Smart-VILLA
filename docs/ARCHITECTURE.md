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
| Application / input | `core/Application`, `core/Input.h`, `main.cpp` | FreeGLUT window, context (4.5 core, debug flag in Debug builds), callbacks, main loop, key bindings, UI overlay, `--capture` and `--benchmark` modes |
| Support | `core/Log`, `core/Paths`, `core/Timer.h` | console + file log with an error counter, project-root discovery, high-resolution timer |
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
| Showcase | `showcase/LivingRoomScene` | procedural architecture, materials, furniture placement, lights, probes, interactions, cameras, time of day |
| UI | `render/TextOverlay` | stb_truetype font atlas + one batched draw call. FreeGLUT's bitmap fonts need the legacy pipeline, so they can't be used |

## 3. Frame pipeline (`Renderer::render`)

```
 Scene update (camera, animations, light fades)          CPU, dt-based
   │
 1 Shadow map        4096² D32F, sun orthographic, fitted to the house + terrace and texel-snapped
 2 Light probes      only when lighting changed: 2 probes × 6 faces × 2 bounces → convolve
 3 Prepass           depth + view-space normals (single-sample)
 4 SSAO              16-sample hemisphere, 4×4 rotation noise, depth-aware blur
 5 Main pass         4× MSAA RGBA16F:  opaque PBR (sorted by material) → sky → transparent (back to front)
 6 Resolve           MSAA → single-sample HDR
 7 Exposure          log-luminance mip chain → temporal adaptation (eye adaptation)
 8 Bloom             6-level progressive down/up-sample (energy-conserving mix)
 9 Tone map          exposure, AgX (or ACES/Reinhard/none), vignette, sRGB encode, dither → RGBA8
10 Overlay + present text UI, blit to the window, swap
```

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
| Forward renderer + MSAA, not deferred | Few lights (15), glass and additive flames are easy in forward rendering, and MSAA gives clean edges on thin mullions and slats. A deferred G-buffer would need TAA/FXAA and a separate transparency path. |
| A depth/normal prepass only for SSAO | Keeps forward shading while still providing screen-space AO |
| HDR (RGBA16F) + tone mapping | Sunlight is ~10⁴ times brighter than the room's shadowed areas, and only HDR + exposure can show both |
| Sun extracted from the HDRI | One coherent sky: the sun's direction, colour and intensity come from the photograph itself, and that energy is removed from the IBL so it isn't counted twice |
| Interior light probes | Without them every surface sees the sky, which turns the ceiling green from the lawn (see screenshot `c03`). Re-captured automatically when lights, doors or curtains change. |
| Procedural architecture | Required by the brief. It also gives exact metric UVs, so textures keep real-world scale on every wall. |
| GLB/glTF via Assimp | glTF is the standard PBR interchange format and maps 1:1 onto our metallic-roughness material |
| vcpkg auto-link disabled | Only freeglut, glew, assimp, opengl32 and psapi are linked. No other library in the shared vcpkg tree (e.g. GLFW) can slip in. |
| `NvOptimusEnablement` export | On hybrid-GPU laptops Windows would otherwise run the program on the integrated GPU |
| Generated `.vcxproj` | `tools/gen_vcxproj.py` keeps the project in sync with the source tree. The result is a normal VS project. |
