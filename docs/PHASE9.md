# Phase 9: photorealistic environment

Everything described here concerns the mountain road north of the estate gate. The program is still
the C++ / OpenGL application `SmartVilla.exe`. Unreal Engine 5.9 and Blender 5.2 run offline, as
authoring tools; nothing of theirs is linked, shipped or needed to run it.

## What each tool does

| Tool | Contribution |
|---|---|
| **Unreal Engine 5.9** (PCG, headless) | Decides *where* plants grow. A graph of eight layers (canopy, forest edge, shrubs, ferns, floor, verge, rocks, debris) reads terrain masks, filters by slope, road distance and moisture, breaks the result into Perlin patches and prunes plants that stand too close. Output: 222,963 points. No meshes, textures, lighting or shaders come from Unreal. |
| **Blender 5.2** (background) | Bakes twig atlases from the scanned trees, decimates wood, renders impostor views, unpacks and thins plants, builds the road, walls, ditches and barriers, and builds the sign. |
| **Python / numpy** | Recovers the twig instances of the scans, computes wind data and crown occlusion, erodes and grades the terrain, chooses species by ecology, packs ground materials, paints the sign. |
| **OpenGL engine** | All rendering, wind animation, wet surfaces, mist, shadows, physics. |

## Forest

- Firs and pines are photoscans from Poly Haven (0.4 to 7 M triangles each). Every twig of the scan
  is recognised as a copy of a prototype and replaced at its original place by bent cards with baked
  colour, cut-out and normals. Three mesh levels and an impostor per tree.
- Ferns, grasses, meadow patches, celandine and shrubs come from Poly Haven (CC0) and BlenderKit.
  The cedars, maples, rocks, logs and stumps of Phase 8 remain.
- `compose_forest.py` gives each PCG point a species (stands change over about 90 m, maples where
  there is light, ferns on damp ground), a size and a stable id. Same masks and seeds, same forest.

## Wind (`shaders/common/instance.glsl`)

The idea is that of Unreal's Pivot Painter 2, with our own data and shader. Each vertex stores the
pivot of its branch, a branch id, its distance from the twig's attachment and baked occlusion.

- **Field:** gusts are noise carried along by the wind, so they cross the forest visibly and
  neighbouring plants move alike. Direction and strength wander slowly; rain strengthens them.
- **Trunk:** small quadratic bend that keeps its length. **Branches** turn about their own pivot at
  their own rate and are carried by the trunk. **Twigs** turn about their attachment.
- **Ground cover** bends about its root in an arc, species by species.
- **Vehicle and walker:** the car's path of the last 1.8 s pushes low plants aside, its airflow
  moves low branches, and both swing back. Not rigid bodies; Jolt is unaffected.
- **Falling leaves:** at most 48, from maples within 45 m, carried by the same wind.
- **Temporal stability:** the pose is a function of the rest pose and the stored state, so last
  frame's pose is evaluated exactly for the motion vectors of the Phase 8.2 resolve.

## Terrain, road and materials

- Gullies, rills and hummocks on the open slopes. The road alignment, its shoulders, the junction at
  the gate, the lay-by and the summit plaza are masked out. Rendering and physics use the same terrain.
- The ditch has a concrete apron up to the asphalt; retaining walls run into the slope and are capped.
- **Fixed bug:** the banking changed sign abruptly near station 450, which left a 17 to 20 cm step at
  the road's edges. The signed banking is now smoothed as a whole.
- Six ground scans in two texture arrays, blended by height, slope, moisture and what grows there.
- Asphalt: exposed aggregate, worn wheel paths, dirt and litter at the edges, puddles in the rain.
- Tyre marks no longer zigzag: the contact point jumped across the wide tyre from frame to frame.

## The sign

A weathered "Welcome to Silent Hill" sign stands at station 454 on the right, with two warm lamps.
Mist thickens smoothly from 104 m to 26 m from it, the light cools slightly, and it clears again
behind you. It is a function of camera distance; the weather itself does not change. The sign has a
collider. The artwork is original; see `THIRD_PARTY_NOTICES.md` about the trademark.

## Rebuilding

Run from the repository root (Git Bash). `world/export/` and the models are not in git.

```bash
python -I tools/fetch_assets.py . ; python -I tools/blenderkit.py fetch-manifest
B="/c/Program Files/Blender Foundation/Blender 5.2/blender.exe"
# BlenderKit sources: GLB (Draco, WebP) -> glTF + PNG
for n in cinnamon_fern grass_patch2 grass_patch3 shrub_44 shrub_45; do
  "$B" -b --factory-startup --python world/scripts/p9/unpack_blender.py -- \
    assets/downloads/blenderkit/p9_$n/p9_$n.glb assets/models/p9src/$n $n 2048
done
py -3.12 -I world/scripts/p9/webp_to_png.py assets/models/p9src/*/*.gltf
py -3.12 world/scripts/p9/build_conifers.py          # one asset at a time, pine_tree needs most memory
py -3.12 world/scripts/p9/build_plants.py
py -3.12 world/scripts/p9/build_ground.py textures
py -3.12 -I world/scripts/p9/sign_textures.py
"$B" -b --factory-startup --python world/scripts/p9/build_sign.py -- assets/models/p9_sign/sign.glb
# world: terrain -> road -> masks -> Unreal PCG -> forest -> ground map
py -3.12 -I world/scripts/design_world.py
"$B" -b world/blender/MRoadGen_SmartVilla_work.blend --factory-startup --python world/scripts/build_world_blender.py --
py -3.12 -I world/unreal/make_masks.py
world/unreal/run.sh import_masks.py
SV_TICK=1 world/unreal/run.sh pcg_forest.py
py -3.12 world/unreal/compose_forest.py
py -3.12 world/scripts/p9/build_ground.py site
```

- `compose_forest.py` takes the data of the Phase 8 species from `world/export/forest_p84.json`. That
  file is a copy of the `forest.json` written by `world/scripts/scatter_forest.py`.
- `UE_ROOT` points to the Unreal installation. Its workspace (`SV_UE_WORKSPACE`) is kept outside the
  repository.

Stills: `python tools/capture_road_views.py <out dir> [view filter]`.

## Checked and not checked

Checked: Release x64 build, still views by day, at sunset, at night and in rain, the scripted
controls test (`--keytest`), and two stills of one view for wind coherence. **Not run:** the
full-route test drive, performance and memory benchmarks, and driving videos. The owner does these.

![Before (left) and after (right), same cameras](images/phase9_before_after.jpg)
![Approaching the sign](images/phase9_sign.jpg)
