# Phase 10: rainy dusk, the bay and the maple woods

The mountain road no longer ends at the old summit. It levels out past a tea house, crosses an arm of
water on a long low bridge and runs on through maple woods to a turnaround, 5.65 km in all. The first
4.33 km keep their line and height exactly (largest change: 0.7 mm).

## The look

- **Rainy dusk** is a fifth mood (**K**): overcast blue light, lamps on, and rain that starts with it.
- **Motion blur** (`shaders/motion_tiles.comp`, `motion_blur.comp`): velocity tiles and a gather along the
  fastest motion nearby, for the cameras that follow the car. **B** while driving switches it off.
- **Wet lens** (`tonemap.frag`): drops refract the previous frame; only for cameras outside the car, in rain.
- **Water beads** on paint and glass, a wetter and darker road film, spray and mirror-like puddles
  (`pbr.frag`). Reflection noise now changes every frame, so temporal anti-aliasing averages it out.
- Wet slopes no longer shine: the ground under the trees keeps its own occlusion.
- Mist stands on the bay (`uFog3`, `Scene::bay`).

## The road

- The utility poles and their wires are gone.
- Grass, weeds and ferns grow up to the asphalt on both sides of the whole road; maples and bushes stand
  behind them. Leaves gather along the edges.
- Guardrails are greyed, rusted at the joints and green at the foot.
- 6 bends carry warning signs, the tight ones chevron boards and a curve mirror. Four old timber houses with
  lit windows, board fences and stone lanterns stand by the new section.
- The bay is a mountain lake in all but name: its water is at 211 m, while the estate's sea is at -18 m.
  The mist hides the difference.

## Pulling away (10.1)

The car used to shake on the spot before it got going. Jolt's tyre has no grip at zero slip, and near a
standstill the slip ratio jumps from zero to hundreds, so all four wheels spun up and bit again on alternate
physics steps (30 Hz) while the traction control cut the engine to 20 %. Now:

- **Static grip** at low speed in the tyre model, handed over to the slip curve between 30 and 60 km/h
  (sideways already by 30 km/h), so the car drives as before from there on.
- **Launch control** in 1st and reverse: a steady push eased in over about 0.3 s, the clutch slipping just
  enough to pass it while the engine holds 3,000 rpm.
- The chase camera's spring no longer depends on the length of the frame, and the body lean uses the
  interpolated velocity.

`SmartVilla.exe --launchtest --offscreen` writes every frame of three launches to `logs/launch.csv`.

| Full throttle, 0.5 to 2 s after the start (mountain road) | before | after |
|---|---|---|
| acceleration | 2.2 to 6.7 m/s2, changing by 0.93 per frame | 4.1 to 6.6 m/s2, changing by 0.02 |
| speed after 1 s / 2 s | 16 / 26 km/h | 20 / 39 km/h |

## Back on the road (10.2)

**Z** while driving puts a crashed, stuck or rolled car back on the road where it left it (P was taken: the
pool lights). On the mountain road the car returns to its lane, facing the way it was travelling; on the estate's
roads, the driveway and the plaza it goes back about 5 m along its own track. It is set down at rest with the slope
and bank of the road under its wheels (set down level on a banked bend, the anti-roll bars threw it into the air),
and the brakes hold until a pedal is pressed.

`SmartVilla.exe --resettest --offscreen` crashes the car in ten ways, presses Z after each and drives on; the log
has the positions, `screenshots/phase10/reset/` the frames.

## Rebuilding the world

```bash
B="/c/Program Files/Blender Foundation/Blender 5.2/blender.exe"
# models and sign faces (all authored here)
py -3.12 -I world/scripts/p10/sign_textures.py
"$B" -b --factory-startup --python world/scripts/p10/build_village.py -- assets/models/p10
# world
py -3.12 -I world/scripts/design_world.py            # line, bay, terrain (about 5 min when the landform changes)
"$B" -b world/blender/MRoadGen_SmartVilla_work.blend --factory-startup --python world/scripts/build_world_blender.py --
py -3.12 -I world/scripts/p10/place_village.py       # houses, signs, fences -> world/export/village.txt
py -3.12 -I world/unreal/make_masks.py
py -3.12 -I world/unreal/compose_forest.py
py -3.12 -I world/scripts/p9/build_ground.py site
```

Unreal is not needed for this: `compose_forest.py` keeps the PCG points of the first section, measures
their density by distance from the road and continues it beyond the old summit. The thick verges, the
maples and the far shore are planted by the same script.

## Checked and not checked

Checked: Release x64 build, still views by day, at sunset, at night and at rainy dusk, and the scripted controls test (`--keytest`).
**Not run:** the full-route test drive, performance and memory benchmarks, and driving videos. The owner
does these.
