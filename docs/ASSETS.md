# Asset sources and licences

Every external file in `assets/` is listed here. The machine-readable source is
`assets/asset_manifest.json`, written by `tools/fetch_assets.py`, which downloads only from the
official sources below. No paid, unlicensed or Phase 1 assets are used. All architecture
(walls, openings, glazing, slats, fireplace, terrace) is generated in code, not imported.

| Asset | Type | Used for | Source | Author | Licence | Modifications |
|---|---|---|---|---|---|---|
| [Meadow 2](https://polyhaven.com/a/meadow_2) | hdri | sky, sun, image-based light | Poly Haven | Sergej Majboroda | CC0-1.0 | none |
| [Laminate Floor 02](https://polyhaven.com/a/laminate_floor_02) | texture | interior floor (oak planks) | Poly Haven | Dario Barresi, Charlotte Baglioni | CC0-1.0 | none |
| [Concrete Slab Wall](https://polyhaven.com/a/concrete_slab_wall) | texture | board-formed concrete west wall, slab, roof, planter | Poly Haven | Dimitrios Savva | CC0-1.0 | none |
| [Plaster Grey 04](https://polyhaven.com/a/plaster_grey_04) | texture | normal map of the painted walls and ceiling | Poly Haven | Rob Tuytel | CC0-1.0 | only the normal map is used at runtime (painted walls/ceiling) |
| [Walnut Veneer](https://polyhaven.com/a/walnut_veneer) | texture | slat wall, hallway door | Poly Haven | Jenelle van Heerden | CC0-1.0 | none |
| [Leafy Grass](https://polyhaven.com/a/leafy_grass) | texture | lawn | Poly Haven | Charlotte Baglioni | CC0-1.0 | none |
| [Mid Century Lounge Chair](https://polyhaven.com/a/mid_century_lounge_chair) | model | lounge chair | Poly Haven | Kuutti Siitonen | CC0-1.0 | none (placed, rotated and scaled at load time only) |
| [Modern Arm Chair 01](https://polyhaven.com/a/modern_arm_chair_01) | model | armchair | Poly Haven | Vibrant Nordic | CC0-1.0 | none (placed, rotated and scaled at load time only) |
| [Modern Coffee Table 01](https://polyhaven.com/a/modern_coffee_table_01) | model | low table under the pendant, by the slat wall | Poly Haven | Amin | CC0-1.0 | none (placed, rotated and scaled at load time only) |
| [Coffee Table Round 01](https://polyhaven.com/a/coffee_table_round_01) | model | coffee table | Poly Haven | Ulan Cabanilla | CC0-1.0 | none (placed, rotated and scaled at load time only) |
| [Modern Wooden Cabinet](https://polyhaven.com/a/modern_wooden_cabinet) | model | media cabinet | Poly Haven | Patrik Pangerl | CC0-1.0 | none (placed, rotated and scaled at load time only) |
| [Potted Plant 02](https://polyhaven.com/a/potted_plant_02) | model | 3 plants (instanced) | Poly Haven | Rico Cilliers | CC0-1.0 | none (placed, rotated and scaled at load time only) |
| [Ceramic Vase 01](https://polyhaven.com/a/ceramic_vase_01) | model | vase on the cabinet | Poly Haven | James Ray Cock | CC0-1.0 | none (placed, rotated and scaled at load time only) |
| [Modern Ceiling Lamp 01](https://polyhaven.com/a/modern_ceiling_lamp_01) | model | globe pendant | Poly Haven | James Ray Cock | CC0-1.0 | none (placed, rotated and scaled at load time only) |
| [Jacaranda Tree](https://polyhaven.com/a/jacaranda_tree) | model | garden tree (optimised copy) | Poly Haven | Rob Tuytel, Rico Cilliers | CC0-1.0 | Original kept unmodified as the Blender source. A derived file models/jacaranda_tree_opt/jacaranda_tree_opt.glb (used at runtime) was produced by tools/blender/prepare_jacaranda.py: meshes split by material, trunk/branches decimated (collapse ratio 0.12), 30% of leaf cards kept (deterministic seed 7) and enlarged 1.25x, diffuse + leaves_alpha merged into one RGBA PNG; 3,863,832 -> 900,111 triangles. |
| [Marble016](https://ambientcg.com/view?id=Marble016) | texture | dark marble chimney breast | ambientCG | Lennart Demes (ambientCG) | CC0-1.0 | only the listed maps were kept |
| [Marble012](https://ambientcg.com/view?id=Marble012) | texture | white marble window sill | ambientCG | Lennart Demes (ambientCG) | CC0-1.0 | only the listed maps were kept |
| [Carpet014](https://ambientcg.com/view?id=Carpet014) | texture | rug; curtain weave normal map | ambientCG | Lennart Demes (ambientCG) | CC0-1.0 | only the listed maps were kept; also used as the curtain weave normal map |
| [Travertine009](https://ambientcg.com/view?id=Travertine009) | texture | terrace pavers | ambientCG | Lennart Demes (ambientCG) | CC0-1.0 | only the listed maps were kept |
| [GlamVelvetSofa](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/GlamVelvetSofa) | model | sofa | Khronos glTF-Sample-Assets | Eric Chadwick; owner Wayfair, LLC (2021) | CC-BY-4.0 | material colour override at load time (default variant) |

## Required attribution (CC-BY 4.0)

> **Glam Velvet Sofa** by Eric Chadwick, © 2021 Wayfair, LLC, from the Khronos glTF-Sample-Assets
> repository, licensed under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
> Changes: the fabric's base colour and roughness are overridden at load time (warm greige velvet
> instead of the navy sheen variant). The file itself is unmodified.

All other assets are CC0 (public domain dedication). Credit is given anyway.

## Software libraries (via vcpkg)

| Library | Licence | Use |
|---|---|---|
| FreeGLUT 3.8 | MIT/X11 | window, OpenGL context, input |
| GLEW 2.3 | Modified BSD / MIT | OpenGL function loading |
| GLM 1.0 | MIT (Happy Bunny) | vector/matrix math |
| Assimp 6.0 | BSD-3-Clause | glTF/GLB import |
| stb_image, stb_image_write, stb_truetype | Public domain / MIT | image decode, PNG screenshots, font baking |

The UI font is the Windows system font Segoe UI, read from `C:\Windows\Fonts` at runtime. It is not redistributed.

## Blender processing (Blender 5.2.1, scripted, reproducible)

* `tools/blender/inspect_models.py`: reports dimensions, triangle counts and materials of every
  model. Placement in `LivingRoomScene.cpp` uses these real dimensions (for example, the coffee
  table is 1.30 m in diameter and is scaled to 0.82 so it suits the room).
* `tools/blender/prepare_jacaranda.py`: the 3.86M-triangle tree would cost more than the
  whole room, so the script:
  1. splits it by material;
  2. decimates the trunk and branches (collapse 0.12);
  3. keeps a deterministic 30% of the leaf cards (enlarged 1.25× so the canopy stays dense);
  4. merges the leaf colour JPEG with the separate leaves_alpha map into one RGBA PNG.

  The result is exported to `assets/models/jacaranda_tree_opt/` (900,111 triangles). The
  original download is kept unchanged next to it as the source.
* The Blender-prepared GLB files can be imported directly into Unity in a later phase.
