# Third-party notices

The MIT License in [`LICENSE`](LICENSE) covers the **original Smart Villa code and
documentation** only (C++ sources, GLSL shaders, tools, docs, and renders made by the project).
It does **not** relicense any third-party library, code snippet, asset or recording listed
here. Each of those stays under its own licence and copyright.

## 1. Libraries

| Library | Licence | How it reaches the build | Licence text |
|---|---|---|---|
| FreeGLUT 3.8 | MIT/X11 | vcpkg (not redistributed here) | vcpkg `share/freeglut/copyright` |
| GLEW 2.3 | Modified BSD / MIT | vcpkg (not redistributed here) | vcpkg `share/glew/copyright` |
| GLM 1.0 | MIT (Happy Bunny) | vcpkg (not redistributed here) | vcpkg `share/glm/copyright` |
| Assimp 6.0 | BSD-3-Clause | vcpkg (not redistributed here) | vcpkg `share/assimp/copyright` |
| stb_image, stb_image_write, stb_truetype (Sean Barrett) | Public domain / MIT (dual) | vcpkg (not redistributed here) | vcpkg `share/stb/copyright` |
| Jolt Physics 5.7.0 (Jorrit Rouwe) | MIT | vcpkg (not redistributed here) | [`third_party/licenses/JoltPhysics-LICENSE.txt`](third_party/licenses/JoltPhysics-LICENSE.txt) |
| meshoptimizer 1.3 (Arseny Kapoulkine; vendors cgltf and fast_obj, both MIT) | MIT | vcpkg (not redistributed here) | [`third_party/licenses/meshoptimizer-LICENSE.txt`](third_party/licenses/meshoptimizer-LICENSE.txt) |
| FastNoise2 1.1.1 + FastSIMD (Jordan Peck) | MIT | **headers vendored** in `third_party/FastNoise2/include`; static libraries built locally by `tools/build_fastnoise2.sh` | [`third_party/FastNoise2/LICENSE`](third_party/FastNoise2/LICENSE), [`third_party/licenses/FastNoise2-LICENSE.txt`](third_party/licenses/FastNoise2-LICENSE.txt) |

Windows Media Foundation, WinMM (`waveOut`) and OpenGL are part of Windows and the GPU driver.
The UI font, Segoe UI, is read from `C:\Windows\Fonts` at run time and is not redistributed.
Blender 5.2 (GPL) is used only as an offline asset-preparation tool; nothing from Blender is
linked or redistributed.

## 2. Code snippets and published techniques

Two short shader functions in `shaders/tonemap.frag` are adapted from published code and keep
their authors' credit in the source:

* **ACES filmic fit** (`acesFitted`): Stephen Hill's fit of the ACES RRT+ODT, as published in
  MJP's BakingLab (`ACES.hlsl`, MIT License).
* **AgX tone mapping** (`agx`, `agxContrast`): the AgX view transform by Troy Sobotka, in the
  minimal polynomial approximation published by Benjamin Wrensch ("Minimal AgX
  Implementation", iolite engine blog, 2023). The terms of the original post apply.

Everything else follows published papers and talks. The techniques are cited in the code and in
[`docs/GRAPHICS_MATH.md`](docs/GRAPHICS_MATH.md), and no code was copied from them:
GPU Gems 1 ch. 1 (Finch) and ch. 7 (Pelzer); Karis 2013 (UE4 shading); Lagarde 2012/2013 and
Lagarde & de Rousiers 2014; Jimenez 2014 (bloom) and 2016 (multi-bounce AO); Olsson et al. 2012
(clustered shading); Fernando 2005 (PCSS); Filament and the Khronos glTF Sample Viewer (PBR
conventions).

## 3. Assets

Assets are **not** stored in this repository, with the exceptions listed below. They are
downloaded from their original sources by the scripts in `tools/`. The full table (author,
source page, licence, modifications) is in [`docs/ASSETS.md`](docs/ASSETS.md) and in
`assets/asset_manifest.json`.

* **Poly Haven, ambientCG**: CC0 1.0. Credited anyway.
* **Khronos glTF-Sample-Assets** (GlamVelvetSofa, GlassVaseFlowers, CarConcept): CC BY 4.0. The
  required attribution is in `docs/ASSETS.md`.
* **BlenderKit** models: BlenderKit Royalty Free licence (a few CC0). They may be used in a
  project but **not redistributed as files**. They are not in this repository; each user
  downloads them with `tools/blenderkit.py`.

### Files that are in this repository

| File | Origin | Licence |
|---|---|---|
| `assets/audio/v8_grains.wav` (+ `.txt`) | Derived by `tools/audio/build_engine_grains.py` from six Freesound recordings (below) | Contains CC BY 3.0 / CC BY 4.0 material: attribution below |
| `assets/audio/v8_start.wav` (+ `.txt`) | Derived from Freesound #360451, "Corvette C5 INOX 2001" by Galarne | CC0 1.0 |
| `assets/textures/tv/villa_feed.jpg` | A render of this project | MIT (project) |
| `docs/images/*`, `deliverables/*.png`, `export/*` | Renders and data produced by this project | MIT (project) |

**Engine sound attribution (CC BY).** The Smart Villa engine sound contains material from
"Acceleration sounds of Ford V8 5 Liter engine" by **noiseloop**
(<https://freesound.org/s/455926/>, CC BY 3.0, <https://creativecommons.org/licenses/by/3.0/>)
and from "ford mustang v8 rear.wav" and "ford mustang v8 rear 4.wav" by **pastori666**
(<https://freesound.org/s/384059/>, <https://freesound.org/s/384056/>, CC BY 4.0,
<https://creativecommons.org/licenses/by/4.0/>). Changes: cut into single engine cycles,
equalised, level-normalised, concatenated, and resynthesised at run time by granular playback.
The bank also contains CC0 material from "S63 AMG V8 Engine Revs" by marcelweiss (#505321),
"Corvette C5 INOX 2001" by Galarne (#360451) and "Audi V8 Acceleration Sound" by
FFKoenigsegg20012017 (#339703).

## 4. Not included

* **Music.** The car stereo and the bedside radio play audio files from a local `Music/`
  folder that each user supplies. No music is included in this repository or its history.
* **Design reference photographs** used during Phase 3 (third-party images) are not included.
* **Trademarks.** The car model is a third-party BlenderKit asset depicting a Mercedes-AMG GT 63.
  Mercedes-Benz and AMG are trademarks of Mercedes-Benz Group AG. This project is not affiliated
  with or endorsed by them.
* **"Silent Hill"** is a trademark of Konami Digital Entertainment. One roadside sign on the mountain
  road is a fan reference to the series. Its model and artwork were made for this project and no
  material from the games or films is included. This project is not affiliated with or endorsed by
  Konami.
* **Unreal Engine.** Unreal Engine 5.9 was used offline to compute plant positions (its PCG
  framework). No engine code, Fab or Megascans content is included or needed to run the program.
