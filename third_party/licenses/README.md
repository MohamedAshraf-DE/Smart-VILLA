# Third-party libraries added in Phase 5

| Library | Version | Licence | How it is used | Source of the binary |
|---|---|---|---|---|
| Jolt Physics (Jorrit Rouwe) | 5.7.0 | MIT (`JoltPhysics-LICENSE.txt`) | rigid-body world, CharacterVirtual walker, VehicleConstraint car, kinematic doors / gates | vcpkg `joltphysics:x64-windows`, built from source by vcpkg |
| meshoptimizer (Arseny Kapoulkine) | 1.3 | MIT (`meshoptimizer-LICENSE.txt`) | vertex-cache / overdraw / fetch optimisation of every imported mesh; far-LOD simplification | vcpkg `meshoptimizer:x64-windows`, built from source by vcpkg |
| FastNoise2 (Jordan Peck) | 1.1.1 | MIT (`FastNoise2-LICENSE.txt`) | OpenSimplex2 fBm height field of the coastal landscape (C API) | built from the pinned tag by `tools/build_fastnoise2.sh` into `third_party/FastNoise2` |
| FastSIMD (Jordan Peck) | pinned by FastNoise2 1.1.1 | MIT (same author and terms as FastNoise2) | compiled into the FastNoise2 static library (SIMD dispatch) | fetched by FastNoise2's CMake build |

No prebuilt binaries from outside these builds are used. Evaluated and not integrated:
Effekseer (MIT) - the few effects needed (running water, hob glow, oven light) are simple
procedural meshes and emissive materials, so a particle runtime would add a second renderer
for no visible gain; Material Maker - not needed, every surface uses scanned PBR sets.
