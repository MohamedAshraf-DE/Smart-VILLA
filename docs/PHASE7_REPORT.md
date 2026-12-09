# Phase 7 — Final Immersive Experience

Phase 7 adds an experience to the approved Phase 6 villa. The renderer, physics, assets and
interactions stay as they were. There are six changes:

* Ultra-only rendering with a fullscreen start.
* A wake-up sequence in the master bedroom.
* A bedside clock radio.
* A car stereo mixed with the engine.
* Switchable rain.
* Updated controls documentation.

Everything is C++ / OpenGL / FreeGLUT. There are no new dependencies: Media Foundation is part
of Windows. The phase uses no downloads and no new external assets.

## 1. Ultra only, fullscreen start

* The Low, Medium and High presets and the **Q** quality key are gone.
* `RenderSettings` defaults are now the former Ultra preset:
  * SSR, contact and spot shadows, SSAO and MSAA 4x;
  * 6 probe faces per frame;
  * LOD distances x 1.5.

  The image is therefore exactly the former Ultra image.
* An interactive session calls `glutFullScreen()` before the first frame. The process is per-monitor
  DPI aware, so the window covers the display at its native pixel resolution.
* **F11** leaves and re-enters fullscreen. `--windowed` starts in a window.
* Automated modes (captures, tests, benchmarks, recordings) keep their fixed sizes.

## 2. Wake-up sequence (`Application::wakePose / wakeLids`, `tonemap.frag`)

The sequence uses the first-person camera only; there is no body model. It lasts 7.2 s and is
built from four segments, each eased with a quintic smootherstep:

1. **Lying, 0–2.4 s.**
   * The eye rests above the pillows on the left half of the king bed at (3.62, F1 + 0.93, 0.95).
   * The gaze moves from the ceiling (+58°) towards the foot of the bed.
   * Breathing adds 6 mm of vertical motion.
2. **Sitting up, 2.4–4.4 s.** The torso pivots about the hips at H = (z 1.60, y F1 + 0.63):
   * the head vector moves from (−0.65, +0.30) to (−0.12, +0.68) by interpolating its angle and
     length;
   * the eye therefore travels on an arc, as a head does, not on a straight line through the
     pillows.
3. **Turning to the edge, 4.4–5.6 s.** The yaw turns 182° → 258°, and the eye drops to the
   seated height on the left edge.
4. **Standing, 5.6–7.2 s.**
   * The body first leans forward: horizontal motion leads, and the vertical rise starts at 25 %
     of the segment.
   * The pitch dips by 8° (looking at the floor).
   * The eye then rises to the walking height F1 + 1.62 beside the bed, facing the balcony
     window.
   * Control passes to the walker on the floor below, with no jump.

**The eyelids** are a per-pixel mask in the tone-mapping pass:

* The open eye is an ellipse with semi-axes 0.85·W by (1 − c)·0.75·H, where c is the closure.
* The ellipse has a smooth edge over the outer 16 % of its radius.
* The covered area shows a dim warm glow: light through closed lids in a bright room.
* The closure curve has two slow heavy blinks and one quick blink later.
* Until 4 s the image is also blurred with a 16-tap golden-angle disc whose radius shrinks to 0.
* Until 3.5 s it is slightly dimmed.

Space, Enter, E, WASD, an arrow key or a click plays the rest at 8x. The same path is used, so
skipping cannot clip either.

Every keyframe pose was rendered with `--look "wake;T;;day;name"` (T = 0.5 … 7.2). The camera
never enters the bed, the pillows, the nightstand or a wall.

## 3. Bedside radio and music decoding (`src/audio/Music.*`)

**The radio** is a procedural clock radio on the left nightstand:

* a walnut cabinet, a felt speaker grille and a snooze bar;
* a smoked display with amber seven-segment digits reading 7:00;
* a green "on" lamp on the new "Radio" light group.

It is an Interactive (`radio`, room "Master bedroom"), so it works with E, a click and the
Smart Home panel. The wake-up switches it on.

**Decoding.** Windows Media Foundation (`IMFSourceReader`) decodes the user's files to float
PCM on a decoder thread. The files are read in place and never modified. The thread feeds
three decks through 2 s ring buffers with an overflow spill:

* deck 0 and deck 1 are the car's cross-fade pair;
* deck 2 is the radio.

The mixer thread only copies from these buffers.

**Start times** (John Denver 1:42, ABD 1:27, the others 0:00):

* These MP3s are VBR without a seek table. Media Foundation's own seek, and the sample times it
  reports after a seek, were measured **0.06–0.43 s off** against a reference decode.
* Instead, every (re)start rewinds to 0, where timing is exact, and counts decoded frames up to
  the start time. Decoding 102 s takes 0.15–0.23 s.
* The result is **sample-accurate** against Windows' own decoder.
* A constant 35 ms difference from ffmpeg remains on the John Denver file only. It comes from how
  each decoder handles the MP3 encoder delay.
* The radio fades in only once audio is decoded. Its first sample is 1:42.000, as measured by
  cross-correlation with an independent decode.

**Spatial radio.** Each frame, the listener pose sets the radio's sound:

| Where you are | What you hear |
|---|---|
| Inside the room | direct sound falling as 1/d beyond 0.7 m, over a reverberant floor of 25 % |
| Outside the room | −10.5 dB (−7 dB through the open door or slider), low-passed towards 700 Hz |
| Further away | fades to silence by about 25 m |

Constant-power panning follows the head direction. A small-speaker EQ is applied: a 140 Hz
high-pass and a 6.5 kHz low-pass.

## 4. Car stereo and mixing

**Controls:**

* While driving, **1–4** select a track. The new track starts at its start time and
  cross-fades in over 1.4 s, with an equal-power sin/cos curve, once 0.25 s of it is decoded.
* **M** pauses and resumes, keeping the position, with 0.4 / 0.6 s fades.
* On foot, 1–4 are the Smart Home shortcuts again; the driving branch handles them first.
* Getting out pauses the stereo. Getting back in resumes it if it was playing.
* At the end of a track the stereo advances to the next one. The radio repeats its song from 1:42.

**HUD.** One quiet line above the dashboard shows the play/pause state, the track number, the
title and the time.

**Mixing:**

* The vehicle bus (engine, tyres, wind) is rendered into its own buffer. It is multiplied by
  1 − 0.4 · music level, which is −4.4 dB at full music, smoothed over about 1 s.
* The Phase 6 engine chain is untouched.
* Measured levels: music RMS about −24 dBFS, the ducked engine about −32 dBFS. The music has
  priority, while load changes and gear shifts stay audible. The peaks leave headroom below the
  existing master soft knee.

**Cabin and chase views:**

| View | Stereo sound |
|---|---|
| Driver's seat | full-band (18 kHz), full stereo width |
| Chase camera | through the body: 1.1 kHz low-pass, 35 % width, −8 dB |

## 5. Rain (Q)

**Cover map.** A 2048² top-down orthographic depth map of the static scene covers
120 × 120 m (about 6 cm texels). It uses the shadow shader, so alpha-tested leaves count and
glass does not.

* It is built once, the first time it rains, in about 22 ms, and read back once for the CPU.
* Orthographic depth is linear, so a stored depth d means the topmost surface is at
  y = top − d · range.
* A point is exposed when its own depth is not behind the stored value, plus a 6 cm bias,
  averaged over 4 taps.
* This decides everything rain does: no drops and no wet floors indoors, under the overhangs
  or in the garage, while the terraces, roofs and garden get wet.
* The car moves, so it is not in the map. Its body box keeps drops out, and its cabin
  (between the pillars, below the roof) stays dry.

**Drops.** 22 000 instanced streaks with no vertex data:

* Each drop is a hash of its instance id: a start point in a 40 × 24 × 40 m box, a terminal fall
  speed of 6.5–10 m/s, and a gusting sea wind.
* The box wraps around the camera with `mod`, so the rain is endless at a fixed cost.
* A streak is the drop's displacement relative to the camera over about 1/30 s of motion blur.
  Walking or driving therefore tilts and lengthens the streaks.
* Streaks are at least 0.8 px wide. When a streak is widened to that, its alpha drops so the
  coverage stays the same, and they do not shimmer.
* The colour is the sky's mean radiance.

**Wet surfaces** (`pbr.frag`):

* **Darkening.** Exposed surfaces darken where water fills their pores, by up to 45 % on porous
  rough materials (after Lagarde 2013). Vegetation darkens by only 25 % and gains little
  gloss: it holds drops rather than a film of water.
* **Gloss.** A water film lowers the roughness, to about 0.05 on flat hard ground. The existing
  SSR then supplies the "subtle extra reflections".
* **Puddles.** On flat hard ground, a noise mask forms mirror-smooth puddles.
* **Ripple rings.** Rings appear in puddles, the pool and the sea:
  * two staggered layers of 25 cm cells;
  * one drop per cell about every 1.1 s;
  * a damped ring expanding at about 0.4 m/s;
  * faded out beyond a few metres, so they never sparkle.

**Sky and light:**

* The cloud threshold falls until the deck closes, and the clear sky turns grey.
* Overcast replaces the HDRI down to the horizon, clamped, so no sun disc shows through.
* The reflected sky becomes an even grey of the reflection map's broadest mip.
* The direct sun drops to 8 %, sky light by 30 %, and the fog thickens and greys.

**Transitions and sound:**

* Rain eases in and out over 6 s. Surfaces wet over about 25 s and dry over about 60 s.
* Rain sound is procedural: a band-passed sheet, a low rumble and individual drop impacts at
  up to about 350/s. It is muffled to 650 Hz and −9 dB under a roof (the cover map at the head),
  with a duller, denser patter in the driver's seat.

**Clear weather is unchanged.** With rain = 0 and wetness = 0, every new branch is skipped,
so the image is unchanged.

**Cost** (RTX 3060 Laptop, 1920×1080, terrace view): 18.8 → 21.0 ms, i.e. 53 → 48 fps. Most of
it is the extra SSR work on the newly glossy wet surfaces.

## 6. Verification (targeted)

**Release x64 build:** no errors and no warnings.

**`--keytest`:**

* Q rain ramps 0 → 1 → 0, and wetness lags behind it.
* While driving, 1–4 and M go to the stereo. On foot, 1 toggles the entrance again.
* The radio prompt shows, and E switches it on and then off.
* There is no rain inside the car.
* 0 errors were logged.

**Other checks:**

| Check | What it verified |
|---|---|
| `--music-test` | start times, cross-fades, pause/resume positions, the radio start at 1:42 and the levels (section 3) |
| `--look` wake-up and rain shots | no clipping; dry interiors and garage; the wet terrace, garden and driveway by day, at sunset and at night |
