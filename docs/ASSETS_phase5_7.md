### Phase 5 libraries

| Library | Licence | Use |
|---|---|---|
| Jolt Physics 5.7.0 (vcpkg) | MIT | physics world: static collision, character controller, vehicle, kinematic doors and gates |
| meshoptimizer 1.3 (vcpkg) | MIT | mesh optimisation of every import; far-LOD simplification of trees, shrubs and boulders |
| FastNoise2 1.1.1 + FastSIMD (built from source) | MIT | OpenSimplex2 fBm height field of the coastal landscape |

The licence texts are in `third_party/licenses/` (see its README for versions and build origin).

### Phase 5 asset use

Phase 5 adds no new downloads. The new roof terrace, kitchen and bath fittings, boundary, gates,
road and coast are procedural; the roof terrace is furnished with the authored outdoor set
(`outdoor_sofa`, `outdoor_armchair`, `outdoor_coffee_table`, `outdoor_dining_*`, `sun_lounger`,
`bar_stool`, `planter_trough`, `topiary_ball_planter`) and existing downloads (Glass Vase
Flowers, Fruit Bowl). The road surface reuses Poly Haven *Clean Pebbles* (CC0) tinted to
asphalt; the landscape uses the existing grass, rock and sand scans. The far LOD of the trees,
shrubs and boulders is derived at load time with meshoptimizer (see GRAPHICS_MATH.md section 22).
The three birch trees at the boundary were replaced by Tree Small 02: the birch leaf texture
has no alpha channel, so its leaf cards rendered as squares.

### Phase 6 assets

| Asset | Type | Source | Author | Licence | Use / modifications |
|---|---|---|---|---|---|
| [S63 AMG V8 Engine Revs](https://freesound.org/s/505321/) (Freesound #505321) | audio | Freesound | marcelweiss | CC0-1.0 | idle, sustained-throttle and falling-rev engine cycles -> granular bank (see below) |
| [Corvette C5 INOX 2001](https://freesound.org/s/360451/) (Freesound #360451) | audio | Freesound | Galarne | CC0-1.0 | idle and free-rev decay (overrun) engine cycles -> granular bank |
| [Audi V8 Acceleration Sound](https://freesound.org/s/339703/) (Freesound #339703) | audio | Freesound | FFKoenigsegg20012017 | CC0-1.0 | full-load gear pulls, 3,600-5,000 rpm -> granular bank (exterior on load) |
| [Acceleration sounds of Ford V8 5 Liter engine](https://freesound.org/s/455926/) (Freesound #455926) | audio | Freesound | noiseloop | **CC BY 3.0** | in-cabin gear pulls -> granular bank (interior on load) |
| [ford mustang v8 rear.wav](https://freesound.org/s/384059/) (Freesound #384059) | audio | Freesound | pastori666 | **CC BY 4.0** | idle engine cycles -> granular bank |
| [ford mustang v8 rear 4.wav](https://freesound.org/s/384056/) (Freesound #384056) | audio | Freesound | pastori666 | **CC BY 4.0** | idle engine cycles -> granular bank |
| `assets/audio/v8_grains.wav` + `v8_grains.txt` (Phase 6 hotfix) | audio (derived) | built by `tools/audio/build_engine_grains.py` | this project, from the six recordings above | CC BY 4.0 / CC BY 3.0 / CC0 parts, attribution below | Freesound previews decoded with `tools/audio/decode_audio.py`; segments cut, equalised (1/3 octave, +-6 dB towards each bank's mean spectrum), level-normalised and concatenated; one line per engine cycle (bank, position, rpm, length, rms). Replaces the Phase 6 `amg_v8_*.wav` loops. The original downloads are not redistributed. |
| `assets/audio/v8_start.wav` + `v8_start.txt` (Phase 6 refinement) | audio (derived) | built by `tools/audio/build_engine_grains.py` | this project, from Freesound 360451 (Galarne, Corvette C5, CC0) | CC0 | The real engine start (starter, catch, flare) at 2.55-4.0 s of the same recording; cranking low-passed at 2.5 kHz, peak -1 dBFS, with its scale to the grain level. Replaces the synthesised start sound. |
| `tub_filler.glb` (floor-standing tub filler, 1.02 m, brushed nickel) | model | authored | this project (`tools/blender/author_furniture.py`) | project | bath: faucet beside the freestanding tub |
| `tub_drain.glb` (72 mm slotted drain cap, brushed metal) | model | authored | this project (`tools/blender/author_furniture.py`) | project | bath: drain in the tub floor |
| Lawn blades | procedural | generated in C++ / GLSL | this project | project | 2,304-blade tile mesh + turf/height map (`VillaSite.cpp`, `shaders/common/grass.glsl`); replaces the BlenderKit `grass_clump.glb` instances on the lawn (the asset itself stays listed above, it is no longer placed) |

**Attribution (CC BY).** The Smart Villa engine sound contains material from
"Acceleration sounds of Ford V8 5 Liter engine" by noiseloop (https://freesound.org/s/455926/,
CC BY 3.0, https://creativecommons.org/licenses/by/3.0/) and from "ford mustang v8 rear.wav"
and "ford mustang v8 rear 4.wav" by pastori666 (https://freesound.org/s/384059/,
https://freesound.org/s/384056/, CC BY 4.0, https://creativecommons.org/licenses/by/4.0/).
Changes: cut into single engine cycles, equalised, level-normalised, and resynthesised at
runtime by granular playback.

CC0 needs no attribution; the author is credited here anyway. Only licensed audio is used: no
recordings from games, films or manufacturer material. Every other Phase 6 change is a
parameter change on existing assets (honed marble roughness, driveway variation, lawn tint).
Sections "Phase 5 ..." and "Phase 6 assets" are maintained by hand below the generated part of
this file.

The UI font is the Windows system font Segoe UI, read from `C:\Windows\Fonts` at runtime. It is not redistributed.
Blender 5.2.1 (GPL) is used only as an offline tool; nothing from Blender is linked or redistributed.

### Phase 7

No new downloaded assets. The bedside **clock radio** is modelled in code (`VillaInterior.cpp`:
walnut cabinet, felt grille, smoked display with seven-segment digits from the project's own
materials). **Rain** (drops, wet surfaces, ripples, sound) is procedural.

The **songs** come from the user's own `Music/` folder. They are decoded on the user's machine
at run time by Windows Media Foundation, part of Windows, and seeked to their start times:
they are never modified, copied, converted, committed (`Music/` is in `.gitignore`) or
redistributed with the project. Without the folder the radio and the car stereo are simply
silent.
