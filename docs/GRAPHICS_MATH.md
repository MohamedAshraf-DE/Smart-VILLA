# Graphics mathematics used in Smart Villa (Phases 2 and 3)

Conventions: right-handed, **Y up, units in metres**. The camera with yaw 0 looks down −Z.
Matrices are column-major (GLM/GLSL), so a point is transformed as `p' = M · p`.

---

## 1. Transformations

A homogeneous point is `p = (x, y, z, 1)` and a direction is `d = (x, y, z, 0)`. A
direction's w = 0, so translation does not affect it.

| Transform | Matrix |
|---|---|
| Translation by t | `T = [[1,0,0,tx],[0,1,0,ty],[0,0,1,tz],[0,0,0,1]]` |
| Scale by s | `S = diag(sx, sy, sz, 1)` |
| Rotation θ about Y | `Ry = [[cosθ,0,sinθ,0],[0,1,0,0],[−sinθ,0,cosθ,0],[0,0,0,1]]` |

Each scene node composes **M_local = T · R · S**, so a vertex is first scaled, then rotated,
then moved. The hierarchy composes **M_world = M_parent · M_local**. Rotations are stored as
unit quaternions `q = (cos θ/2, sin θ/2 · axis)`: they avoid gimbal lock and can be
interpolated.

**Hinged door (rotation about a pivot that is not the origin).** Rotating about the hinge
line at point h is `T(h) · R · T(−h)`. We get this for free by making the door leaf a child of
a *hinge node* placed at h: the leaf is modelled with its hinge edge at x = 0, and the hinge
node's matrix `T(h) · Ry(θ)` swings it.

**Normals.** Under non-uniform scale, normals must be transformed by the
*normal matrix* `N = (M₃ₓ₃⁻¹)ᵀ`, not by M. Otherwise they stop being perpendicular to the
surface. It is computed on the CPU per draw.

**Camera.** The view matrix is `V = lookAt(eye, eye + f, up)` with forward
`f = (sin yaw · cos pitch, sin pitch, −cos yaw · cos pitch)`. The projection is the standard
perspective matrix with vertical FOV φ: `P[0][0] = 1/(a · tan(φ/2))`, `P[1][1] = 1/tan(φ/2)`,
and clip coordinates are `P · V · M · p`. After the divide by w the GPU maps to the viewport.

**Frame-rate independence.** Every motion is `x += v · Δt`, where Δt is the measured frame
time in seconds (clamped to 0.1 s after a stall).

**Easing.** Doors, curtains and light fades use smoothstep `e = t²(3 − 2t)`, which has zero
velocity at both ends. Camera fly-to uses easeInOutCubic. The cinematic path uses
**Catmull-Rom** splines through the bookmarks:
`p(t) = ½[(2P₁) + (−P₀+P₂)t + (2P₀−5P₁+4P₂−P₃)t² + (−P₀+3P₁−3P₂+P₃)t³]`.

**Collision.** The walking camera is a circle of radius 0.22 m in the XZ plane. Against each
axis-aligned box, it moves on X, tests, then moves on Z and tests. This makes the camera
slide along walls instead of stopping dead.

**Picking.** A ray `o + t·d` is tested against an object's AABB with the slab method:
`t₁ = (min − o)/d`, `t₂ = (max − o)/d`, `t_near = max(min(t₁,t₂))`, `t_far = min(max(t₁,t₂))`.
It's a hit if `t_near ≤ t_far` and `t_far ≥ 0`.

---

## 2. Physically based shading (Cook-Torrance, metallic-roughness)

Outgoing radiance for a light of radiance Lᵢ from direction l (`shaders/common/brdf.glsl`):

```
L_o = ( k_d · albedo/π  +  D·V·F ) · L_i · (n·l)
```

| Term | Formula | Meaning |
|---|---|---|
| D (GGX / Trowbridge-Reitz) | `α² / (π((n·h)²(α²−1)+1)²)`, α = roughness² | how many microfacets face the half vector h = normalize(l+v) |
| V (height-correlated Smith) | `0.5 / (n·l·√((n·v)²(1−α²)+α²) + n·v·√((n·l)²(1−α²)+α²))` | microfacet self-shadowing; it already contains the `1/(4 n·l n·v)` term |
| F (Schlick) | `F₀ + (1−F₀)(1−v·h)⁵` | reflection rises at grazing angles |
| F₀ | `mix(0.04, albedo, metallic)` | dielectrics reflect ~4%; metals reflect their colour |
| k_d | `(1 − F)(1 − metallic)` | energy not reflected is diffused; metals have no diffuse |

**Specular anti-aliasing.** Small, shiny normal-mapped details flicker. The roughness is
widened by the screen-space variance of the normal (`dFdx`, `dFdy`), following Kaplanyan 2016.

**Linear vs sRGB.** All lighting is computed in *linear* light. Colour textures are stored as
`GL_SRGB8_ALPHA8`, so the GPU converts them to linear when sampling. Roughness, metallic, AO
and normal maps are data and are stored linear. Only the final tone-mapping pass converts
back to sRGB: `c ≤ 0.0031308 ? 12.92c : 1.055c^(1/2.4) − 0.055`.

**Normal mapping.** The tangent-space normal from the map is moved to world space with the
TBN matrix `[T, B, N]`, where `B = sign · (N × T)` and `sign` is the stored handedness. Normal
maps are stored as two channels (RG8); z is reconstructed as `√(1 − x² − y²)`.

**Lights.** Spot/point lights use inverse-square falloff with a smooth range window:
`E = I / d² · saturate(1 − (d/r)⁴)²`. Spot cones use
`smoothstep(cos θ_outer, cos θ_inner, l·dir)`. Colours come from a black-body
**Kelvin → RGB** approximation (3000 K downlights, 1700 K fire).

---

## 3. Shadows: shadow mapping with PCSS

1. **Depth from the sun.** The scene is rendered from the sun with an orthographic projection
   fitted to the house's bounding box. The projection is snapped to whole texels so shadows
   don't shimmer when the camera moves.
2. **Test.** A world point p is projected into the map: `s = Bias · P_sun · V_sun · p`. It is
   in shadow if its depth is greater than the stored depth.
3. **Acne prevention.** *Normal-offset* bias (the lookup position is pushed along the normal
   by about one texel) plus slope-scaled polygon offset while rendering the map.
4. **PCSS (percentage-closer soft shadows).** Real shadows are sharp at contact and blur with
   distance.
   * *Blocker search:* average the depths of occluders d_b around the receiver.
   * *Penumbra width:* `w = (d_r − d_b) · 2·tan(θ_sun)`, where θ_sun is the angular radius of
     the sun (0.43°).
   * *Filtering:* 16 Poisson-disc samples within w, each a hardware comparison
     (`sampler2DShadow` gives bilinear PCF), with the disc rotated per pixel by
     interleaved-gradient noise.

## 4. Ambient occlusion (SSAO)

For each pixel, 16 kernel points in a hemisphere around the normal (scaled radius 0.45 m)
are projected to the screen. A point is occluded if the stored depth there is in front of it.
A range check `smoothstep(0, 1, r / |Δz|)` prevents distant objects from darkening edges.
A 4×4 noise texture rotates the kernel per pixel, and a depth-aware blur removes the
pattern. AO only darkens **ambient** light (direct sunlight is shadowed by the shadow map).
A *multi-bounce* correction (Jimenez 2016) keeps bright materials from turning grey, and
specular occlusion is derived from AO and roughness.

## 5. Image-based lighting (IBL)

The HDRI (an equirectangular photograph of a real sky) is the light source for everything
that is not the sun.

* **Equirectangular → cube map:** for a direction d, `u = atan2(d.z, d.x)/2π + ½`,
  `v = asin(d.y)/π + ½`.
* **Sun extraction:** pixels brighter than a threshold
  `L_clamp = clamp(0.02 · L_max, 20, 200)` are treated as sun. Their excess radiance times
  the texel solid angle `ΔΩ = (2π/W)(π/H)cos(latitude)` gives the sun's irradiance, and its
  weighted average direction is the sun direction. The sun is removed from the IBL and
  becomes the shadow-casting directional light, so it is not lit twice.
* **Diffuse irradiance** `E(n) = ∫ L(ω)(n·ω)dω`, cosine-importance-sampled, 512 samples.
* **Specular (split sum, Karis 2013):**
  `∫ L·f·cos ≈ (pre-filtered L for roughness) × (F₀·A + B)`.
  The first factor is a cube map whose mip i is the environment convolved with the GGX lobe
  for roughness i/5. The second is a 2D LUT of A and B over (n·v, roughness).
  *Filtered importance sampling* reads a blurrier mip per sample to remove noise.
* **Interior light probes:** a sky-only IBL is wrong indoors, because it lights the ceiling
  with the lawn and ignores walls. The renderer therefore *renders the room itself* into a
  cube map from a capture point, convolves it the same way, and does this twice. Bounce 2
  sees bounce 1, so light bounces twice. Reflections are **box-projected**: the reflection
  ray is intersected with the room's box, and the cube map is sampled toward the hit point
  from the capture point. This makes reflections in the marble line up with the actual
  windows. Two probes (living room and hallway) are blended by position with a 0.1 m fade.

## 6. HDR, exposure, bloom and tone mapping

* **Auto exposure:** the average of `log(luminance)` (via a mip chain) is the geometric-mean
  scene luminance L̄. It adapts over time: `L̄ₜ = L̄ₜ₋₁ + (L̄ − L̄ₜ₋₁)(1 − e^(−Δt·k))`.
  Exposure is `0.18 / L̄`, so average grey maps to 18% reflectance, as in a camera.
* **Bloom:** progressive down-sampling (13-tap filter with Karis averaging against fireflies)
  and up-sampling with a tent filter, mixed at 3.5%. This imitates light scattering in a lens.
* **Tone mapping:** maps unbounded HDR to [0,1]. **AgX** (default) desaturates very bright
  colours gracefully (fire, sun patches). ACES and Reinhard are available for comparison
  (F9 key, screenshots `c08`/`c09`).
* **Dither:** ±1/255 triangular noise before 8-bit output removes banding in the sky and on
  painted walls.

## 7. Anti-aliasing

4× **MSAA**: the rasteriser stores 4 coverage/depth samples per pixel, and the resolve pass
averages them. Thin geometry (mullions, slats, chair legs) stays stable while moving.
Texture aliasing is handled by mipmaps + 16× anisotropic filtering, and specular aliasing by
the roughness widening in section 2.

---

# Phase 3 additions

## 8. Clustered lighting (101 lights)

The view frustum is cut into **froxels**: 64 × 64-pixel screen tiles × 24 depth slices. The slices
are spaced exponentially, so near slices are thin and far slices thick, matching perspective:

    slice(z) = ⌊ log(z) · S / log(far/near) − S · log(near) / log(far/near) ⌋,   S = 24

A compute shader (`cluster_cull.comp`) intersects each light's bounding sphere (spot lights:
the sphere around their cone) with each froxel's view-space box and writes up to 64 light
indices per froxel. The fragment shader evaluates only the lights listed for its own froxel,
so cost depends on the lights that actually reach a pixel, not on the 101 in the villa.

## 9. Auto exposure from a histogram

The HDR frame's log₂ luminance is binned into 128 bins (`histogram.comp`). `exposure.comp`
averages the bins between the 40th and 95th percentiles, which ignores dark corners and tiny
bright sources (sun disc, lamp bulbs, glints). The metered value is then

    L_target = clamp(L_measured, L_min(phase), L_max(phase))           (log₂ units)
    L_t      = L_{t−1} + clamp((L_target − L_{t−1})(1 − e^{−k·Δt}), ±r·Δt)
    exposure = 0.18 / 2^{L_t} · 2^{bias(phase)}

The clamp is what keeps **night dark**: a camera that may only brighten a scene down to
L_min = −6.2 cannot turn a moonlit lawn into daylight, while a lamp-lit interior still gets
enough exposure. The rate limit r (EV per second) prevents flashes when walking from a dark
room onto the sunny terrace. Phase changes interpolate the clamps with smoothstep, so
transitions are gradual.

## 10. Calibrating the four skies

Each HDRI from Poly Haven is normalised for display, not for a common camera. Metered with the
clamps open (garden view), the four skies gave log₂ average luminance −1.7 (afternoon), −0.6
(sunset), −0.1 (dusk) and −1.5 (night). Real ratios are roughly 1 : 2^{−1.5} : 2^{−4} : 2^{−7.5}.
Each phase therefore scales its sky (and the extracted sun) by `skyIntensity` = 1, 0.22, 0.025,
0.009. Lamps keep their absolute intensity, so after dark they dominate, as in reality.
Between phases the intensity is blended in **log space**, `I = 2^{lerp(log₂ I_a, log₂ I_b, t)}`,
so a fade over four stops looks even instead of collapsing in the first instant.

## 11. White balance of lamp colours (von Kries)

`kelvinToRGB(T)` returns the linear chromaticity of a black body, e.g. 2900 K ≈ (1, 0.45, 0.17).
Rendered as-is, every warm-lit room turns saturated orange: an uncorrected camera. A
photographer sets the white balance near 3200–3500 K. Per-channel (von Kries) adaptation to a
3400 K white point does the same:

    c(T) = rgb(T) / rgb(3400 K),     then normalised so max(c) = 1

A 2700 K lamp stays visibly warmer than a 4000 K one, and the daylight sky is unaffected.

## 12. Depth pre-pass and invariance

The main pass first renders depth only into the 4× MSAA target, then shades with
`glDepthFunc(GL_LEQUAL)` and depth writes off. A sample is shaded only if its depth equals the
nearest depth, so each visible sample runs the expensive PBR shader once, however many
surfaces overlap it (leaf layers, hedges, furniture behind furniture). Two conditions make it
exact:

* Both passes must compute **bit-identical** `gl_Position`. They are different programs built
  from the same `pbr.vert`, so the output is declared `invariant`.
* Alpha-to-coverage leaves must cover the **same samples** in both passes. The pre-pass
  computes the same sharpened coverage `a' = clamp((a − cutoff)/fwidth(a) + 0.5, 0, 1)` as the
  shading pass, and the hardware turns equal a' into equal sample masks.

Measured at 1920 × 1080 (garden view): main pass 15.8 → 8.6 ms.

## 13. A NaN that spread through the probes

Black ground-floor rooms were traced to 9 of 11 probes containing only NaN. The source was
`pow(1 − u, 5)` in the Schlick Fresnel term: rounding can make `u = dot(V, H)` slightly larger
than 1, and `pow` of a negative base is undefined in GLSL (NaN on this GPU). One NaN pixel in
a probe face spreads to every texel of the convolved irradiance map (each output integrates
the whole sphere), and then to every probe that sees that room in the next bounce. All such
bases are clamped, `pow(max(1 − u, 0), 5)`, and probe capture logs the mean irradiance per
probe at start-up so a repeat would be visible immediately.

## 14. Cameras defined by look-at points

Viewpoints and the tour are defined by an eye position and a target. With the camera's
convention `forward = (sin ψ cos θ, sin θ, −cos ψ cos θ)`:

    d = normalize(target − eye),   ψ = atan2(d.x, −d.z),   θ = asin(d.y)

which replaced hand-entered yaw angles, several of which were looking away from the subject.

## 15. Ground following and stairs

The first-person camera queries the highest walkable surface under it whose top is at most
one step (0.45 m) above the current feet height, falling back to the terrain height function.
The eye height then eases toward it, `y ← y + (target − y)(1 − e^{−λΔt})` (λ = 14 going up,
10 going down), which climbs the 0.18 m risers of the stair smoothly at any frame rate.

**Phase 4 fix: never fall through a floor.** A move is now also refused when the floor under
the new position would be more than 1.5 m *below* the current one. Storeys are 3.6 m apart and
terrain banks drop at most about 1 m, so walking stays free. Before this, a footstep landing in
the 40 mm joint between the top tread and the first-floor slab found only the ground floor, and
the player dropped through the slab. The joint now also has a walk strip.

## 16. Pool water (Phase 4, after GPU Gems 1 ch. 1)

**Surface normal: a sum of directional waves.** For waves `h(p,t) = Σ Aᵢ sin(kᵢ dᵢ·p − ωᵢ t + φᵢ)`,
the gradient is analytic: `∇h = Σ Aᵢ kᵢ dᵢ cos(kᵢ dᵢ·p − ωᵢ t + φᵢ)`, so `N = normalize(−∂h/∂x, 1, −∂h/∂z)`.
No vertices move and no normal texture is needed.

- **Sizes.** A pool is sheltered water, so there is no swell. The six wavelengths run from
  0.9 m down to 0.12 m, with amplitudes from 2 mm down to 0.25 mm, so the slopes `kA` are about 0.013.
- **Speed.** Each wave travels at the capillary-gravity dispersion rate, `ω² = g k + (σ/ρ) k³`
  (with `σ/ρ = 7.3·10⁻⁵ m³/s²`), so short ripples move faster than gravity waves would.
- **Ripples.** A drifting value-noise gradient adds cat's-paw ripples. A low-frequency gust
  term modulates them.

**Anti-aliasing by slope variance.** Each wave fades out once its wavelength drops below about
two pixels of surface footprint (`px = |fwidth(P.xz)|`). Its lost slope variance `½(kA)²` is not
thrown away. It is added to the GGX roughness of the sun glint, `α = √(0.012² + 2·Σ½(kA)²)`
(the LEAN / Toksvig idea). Distant water therefore turns into a wider, softer highlight instead
of sparkling noise.

**Light transport at the surface.**
- *Reflection:* Schlick Fresnel with `F₀ = 0.02` (water IOR 1.33). The reflection uses
  screen-space reflections, falling back to the probe or sky.
- *Refraction:* the opaque scene image, sampled at a UV offset by `N.xz`. The offset shrinks
  with depth so far water does not swim.
- *Absorption:* Beer-Lambert, `T = exp(−σₐ·d)`, where `d` is the view-ray length through the
  water (scene depth minus surface depth).
  - With `σₐ = (0.40, 0.07, 0.035) m⁻¹`, red dies first and deep water turns turquoise.
  - The absorbed fraction `1 − T` is replaced by in-scattered sky light,
    `σ_s · E_up + glow`. At night, `glow` is the pool-light group's emission.
- *Output:* `colour = refr·(1 − F) + refl·F + sun glint`.

**Caustics (pool floor and walls).**
- *Pattern:* the bright network is the edge set of an animated Voronoi diagram. The intensity
  is `1 − smoothstep(0, w, F₂ − F₁)` of the two nearest feature points, at two scales.
- *Energy:* it is remapped to a multiplier with mean ≈ 1, because caustics redistribute light
  and do not add it. Blurring widens `w` and lowers the contrast by `0.07/w`, leaving the mean
  unchanged.
- *Projection:* the pattern is sampled where the *refracted* sun ray enters the water. By
  Snell's law (`sin θₜ = sin θᵢ / 1.33`), a floor point at depth `D` maps to
  `p + Lₜ.xz · D / Lₜ.y`.
- *Depth falloff:* it is attenuated by `exp(−σₐ·D·1.6)` and blurred with depth.

## 17. Lawn grass that belongs to the lawn (Phase 4)

About 5,600 instances of a 1.5k-triangle grass clump (BlenderKit) are placed on a jittered
0.36 m grid. They are drawn only within 8.75 m of the camera. Three things make them read as
part of the turf rather than as dark blotches:

1. **Distance fade without popping.**
   - In the vertex shader, every vertex is pulled toward its instance origin (and 4 cm into
     the ground) by `f = 1 − smoothstep(5, 8.5, |cam − origin|)`.
   - Clumps therefore shrink smoothly into the textured lawn before the LOD cut at 8.75 m
     removes them.
2. **Ground-normal shading.**
   - The blade normal is bent toward the terrain normal: `n' = normalize(mix(n, +Y, 0.5))`.
   - Back faces of these double-sided cards keep it un-flipped. Flipping a bent normal points
     it at the soil, which turned half the blades black.
3. **No self-occlusion.**
   - Grass is left out of the depth buffer that SSAO and screen-space contact shadows read.
   - Otherwise every 14 cm clump darkens a halo of lawn around itself.
   - The grass still occludes and receives the sun's shadow map.

The blade texture had no alpha (blades painted on black), so the cut-out mask was derived at
preparation time: `α = smoothstep(0.03, 0.09, luminance)`.

## 18. Shadow cascade seam (Phase 4)

Cascade 0 used PCSS (penumbra ∝ receiver-to-blocker distance) and cascade 1 used a fixed
1.5-texel PCF. A 7 m tree therefore cast a soft shadow on one side of the split and a hard
one on the other, and a straight seam crossed the lawn. Both cascades now use PCSS, which
gives the same world-space penumbra. They are cross-faded over the outer 16% of cascade 0:
`s = mix(s₀, s₁, smoothstep(0.84, 0.99, max|ndc.xy|))`.

## 19. Tree LODs by leaf-island thinning (Phase 4)

Decimating a leaf mesh collapses cards into slivers. Instead, each LOD keeps a random subset
of whole leaf islands, with probability `keep`, using a deterministic seed. Each survivor is
scaled about its own centroid by `grow`, so canopy coverage stays roughly constant:
`coverage ∝ keep · grow²`. Wood meshes are collapse-decimated.

| Tree | LOD 0 | LOD 1 | LOD 2 | Bands |
|---|---|---|---|---|
| Olive | 277k | 66k | 19k | 0 / 10 / 22 m |
| Pine | 161k | 73k | 19k | 0 / 10 / 22 m |

## 20. The driven car: wheel transforms (Phase 5)

Jolt's `VehicleConstraint` simulates the body, four suspension springs, the tyres, the engine,
the gearbox and two differentials. The imported AMG GT model keeps its own node hierarchy, so
each frame the simulated pose is copied onto the model rather than replacing it.

* **Body.** The car node gets the rigid body's position and rotation directly.
* **Wheels.** Jolt reports each wheel's transform `W_i` in body space (steer, spin and
  suspension travel together; `GetWheelLocalTransform(i, right = -X, up = +Y)` because the model
  faces +Z and its +X is the driver's side). The wheel node sits somewhere in the model's
  hierarchy under a parent transform `P` (parent-of-wheel → model space), with its own original
  local matrix `M0`, and its geometry is centred at `c_i` in model space. The new local matrix is

  ```
  local_i = P^-1 · W_i · T(-c_i) · P · M0
  ```

  Read right to left: take the wheel as authored (`P · M0` puts it in model space), move its
  centre to the origin (`T(-c_i)`), apply the simulated wheel transform (rotation about its own
  centre, then translation to the simulated position), and express the result back in the
  parent's frame (`P^-1`). Brake calipers use the same formula with the spin removed:
  `W = T(centre) · R_y(steer)`, so they steer with the wheel but do not rotate with it.
* **Wheel order.** Wheels are identified by the sign of their rest centre: FL/FR have `z > 0`,
  and the left wheel has `x > 0` (model +X is the left side).
* **Steering.** Speed-sensitive, like a real rack: the steering *target* is limited to
  `1 / (1 + 0.025 v)` of full lock, and the steering *rate* to `2.6 / (1 + 0.06 v)` per second,
  with `v` in m/s. At 100 km/h this gives about 59 % of lock, reached in about 1 s.
* **Brake before reverse.** S while rolling forwards (or W while rolling backwards) brakes
  first and selects reverse only below 0.3 m/s, as in Jolt's vehicle sample.
* **Parked car.** Hand brake plus all four brakes. After 20 frames at rest the body is put to
  sleep, because a tyre model at near-zero slip otherwise creeps a few millimetres per second.

## 21. The world height function: estate, landscape, road and coast (Phase 5)

One function `h(x, z)` answers every height query: terrain meshes, planting, the walker,
the car (through a Jolt height field), and the road ribbon. It blends four parts.

* **Landscape.** `n(x, z)` is FastNoise2 OpenSimplex2 fBm: 5 octaves, gain 0.5, lacunarity
  2.1, feature scale 260 m. It is evaluated once on a 1024 × 1024 grid at 4 m spacing,
  normalised to [-1, 1] by its maximum magnitude, and sampled bilinearly. The coastline is a
  sum of three sines:

  ```
  coastZ(x) = 118 + 22 sin(0.0062x + 0.9) + 9 sin(0.019x + 2) + 4 sin(0.047x)
  d = coastZ(x) - z              (> 0 inland)
  base = -2.5 - 17.5 (1 - smoothstep(4, 75, d))        sloping down to the beach (sea level -18)
  ```

  Offshore the sea floor falls away; the plateau rises inland; hills grow with distance from
  the estate, and the relief is scaled by `n`.
* **Estate blend.** Outside the estate rectangle, at distance `dOut`, the height blends from
  the Phase 4 estate terrain to the landscape over 8 m:
  `h = est + (land - est) · smoothstep(0, 8, dOut)`.
* **Road flattening.** The loop road's centre line is a rounded rectangle: centre (0, 2),
  half-extents 31.5 × 48 m, corner radius 12 m. Its signed distance is the standard box SDF
  shrunk by the radius:

  ```
  q = |p - c| - (halfExtents - r)
  sdf = |max(q, 0)| + min(max(q.x, q.z), 0) - r
  ```

  The road profile `roadHeight(z) = -0.02 - 3.98 · smoothstep(-40, 55, z)` descends gently
  towards the sea. The terrain is pulled to it with weight `1 - smoothstep(4.5, 12, |sdf|)`:
  flat under the 7 m carriageway and the verges, then easing into the landscape. A second
  weight flattens the driveway corridor between the gate and the road.
* **Collision.** Jolt receives two height fields: 0.5 m cells over ±128 m (roads, verges,
  estate) and 4 m cells over ±1024 m. The coarse field has a `cNoCollisionValue` hole where
  the fine one is, so the two never overlap.

## 22. Far LOD with meshoptimizer (Phase 5)

The ~950 landscape trees only need a silhouette, so a fourth LOD is derived at load time from
LOD 2:

* **Solid parts (trunks, rocks).** `meshopt_simplify` reduces to 10 % of the indices with a
  5 % error bound (relative to the mesh extent). If it stays above twice the target, `meshopt_simplifySloppy`
  (vertex clustering) is used instead.
* **Leaf cards.** These cannot be simplified: every card is two triangles, and collapsing
  edges makes holes. They are thinned instead.
  * Connected components (cards) are found with union-find over shared vertices.
  * About 16 % are kept with a deterministic hash.
  * Each survivor is scaled about its own centre by `1/√keep ≈ 2.5`.

  Card area scales with the square of the scale factor, so the canopy's projected area, and
  therefore its coverage and colour at distance, is preserved:
  `keep · (1/√keep)² = 1`.

Results: olive 18.8k → 2.6k triangles, pine 19.4k → 2.7k, Tree Small 02 31.2k → 5.5k. Every
imported mesh also goes through `meshopt_optimizeVertexCache`, `optimizeOverdraw` and
`optimizeVertexFetch` (better post-transform cache reuse, front-to-back triangle order within
the mesh, and sequential vertex reads).

## 23. Shadow caching with a moving car (Phase 5)

Phase 4 re-rendered a shadow map only when a hash of every caster changed. A driven car
changes that hash every frame, which would re-render both sun cascades (about 2.9 ms).
Phase 5 splits the cache:

* **Per region.** The hash covers only the casters whose world bounds touch the region: the
  cascade box (grown by 30 m upwards for casters above it), or, for a spot light, its range
  cube. A car on the loop road therefore leaves the house's spot-light tiles alone.
* **Static and dynamic.** Nodes flagged `dynamic` (the car) are excluded from the static hash.
  Each cascade keeps a *static* depth layer, rendered only when the static hash or the sun
  changes. The live layer is a copy of it (`glCopyImageSubData`, about 0.2 ms for 4096² × 32F),
  with the dynamic casters drawn on top. That happens only while a dynamic caster is in the
  cascade or has just left it.

Measured on the driving benchmark: the Shadows pass fell from 2.9 ms to 0.66 ms per frame.

## 24. Sea surface (Phase 5)

The sea is a large flat mesh at y = −18 with the `Sea` shading model.

* **Waves.** Its normal is the gradient of eight deep-water waves. Each obeys the dispersion
  relation `ω = √(g k)`, with `k = 2π / λ` and wavelengths from 61 m down to 1.7 m. The slopes
  `k·A` stay between 0.018 and 0.05, so the open sea is calm.
* **Ripples and wind patches.** Value-noise ripples are added on top, and a very
  low-frequency noise modulates the whole gradient, so wind patches read as rougher and
  smoother areas.
* **Filtering.** A wave shorter than about 4 pixels is faded out, `keep = 1 −
  smoothstep(0.12λ, 0.45λ, pixelFootprint)`, and its slope variance
  `lostSlope += ½ s² (1 − keep)` goes into the reflection roughness. Detail that cannot be
  resolved becomes a broader, dimmer reflection, as in Toksvig / LEAN mapping, instead of
  sparkling noise.
* **Shading.** Shading uses Fresnel (Schlick), screen-space reflections within 160 m, the
  probe/sky reflection beyond, a sun glint, absorption `(0.32, 0.075, 0.045)` per metre and
  in-scatter `(0.006, 0.045, 0.06)`. Near the beach the water is shallow, so absorption lets
  the turquoise sand show. The terrain shader blends sand, wet sand and rock by height above
  the water and by slope.

## 25. Doors, drawers and running water as transforms (Phase 5)

Every interactive element is a scene node driven by an eased state `e ∈ [0, 1]`
(`easeInOut(t) = t²(3 − 2t)`):

| Element | Transform | Formula |
|---|---|---|
| hinged door, fridge, pantry, pedestrian gate | rotation about the hinge line | `R_y(closedYaw + e · swing)` at the hinge point |
| sliding glass, main gate | translation | `x = x0 + e · travel` |
| drawer | translation out of the cabinet | `x = x0 − 0.8 · depth · e` |
| curtains | scaling | `scale.x = mix(1, 0.22, e)` |
| tap and shower water | scaling (falls from the outlet) | `scale.y = max(e, 0.001)` with the outlet at the node origin |

Physical collision follows the same transform. Each element has a box in its node's local
frame (door leaf, glass panel, gate, drawer). Jolt moves a kinematic body to
`world · centre(box)` with the node's rotation using `MoveKinematic`. A swinging door
therefore pushes the walker instead of letting it pass, and an open door blocks only where its
leaf rests.

## 26. Autopilot for the driving benchmark (Phase 5)

`--benchmark N --drive` measures frame times while the car laps the loop road. The autopilot
is pure pursuit:

* **Path.** Waypoints run down the driveway, then clockwise around the rounded-rectangle
  centre line, with six points per 90° corner.
* **Look-ahead.** The current waypoint advances once it is closer than 8 m.
* **Steering.** It is proportional to the signed angle between the car's heading `f` and the
  direction `d` to the waypoint: `steer = clamp(2 · atan2(f × d, f · d), −1, 1)`.
* **Speed.** The target follows the largest heading change to the next five waypoints:
  `v* = mix(14, 4.5, clamp(turn / 1.2))` m/s. It brakes (throttle −1 while rolling forward)
  above `v* + 1.5`.

# Phase 6 additions

## 27. Procedural lawn blades (after GPU Gems 1 ch. 7)

The Phase 4–5 lawn was a texture plus 5,639 clump meshes. The clumps shrank away between 5
and 8.5 m, which left a visible circle of grass around the camera. Phase 6 builds every blade
in the vertex shader (`shaders/common/grass.glsl`, the `uFade.w == 1` branch of `pbr.vert`).

**Data.**
- One 2 × 2 m tile holds 2,304 blades (a 48 × 48 jittered grid, 576 blades/m²). Each blade
  has 7 vertices: two levels of quads and a tip.
- The tile is instanced over each 2 m cell that holds turf (222 tiles), with random 90°
  rotations so the pattern doesn't repeat.
- Each vertex carries:
  - its blade's root `(x, z)` (in the normal slot);
  - `(u, v)` across and up the blade;
  - height, width, facing and a random `r ∈ [0, 1)` (in the tangent slot).
- An RG32F map (440 × 300 at 0.1 m) stores turf coverage (2 × 2 supersampled, so edges are
  soft) and ground height.
  - A blade's root is placed at the ground height, so it follows the terrain.
  - The blade is scaled by `smoothstep(0.3, 0.7, coverage)`, so no blade grows on paths,
    beds or paving.

**Density with distance.** A blade's projected area falls as `1/d²`. The shader keeps a blade
while `r < keep(d)`, with `keep(d) = min(1, (d₀/d)²)` and d₀ = 7 m, so the number of blades
per pixel (and the vertex work per pixel) stays roughly constant.
- Near the threshold the blade shrinks smoothly: `h · smoothstep(r, r + 0.1, keep)`. Blades
  never pop, and there is no circle.
- Thinned blades widen, up to 2× (`w · mix(1, 2, 1 − keep)`), so coverage stays even.
- Everything fades to 0 between 26 and 29 m, where the textured lawn takes over.
- Because the blades are sorted by `r`, three LOD meshes are prefixes of the full one:
  `r < 1` to 12 m, `r < 0.5` to 18 m, `r < 0.2` to 30.5 m (by tile centre distance).
- Any blade lies at most √2 m from its tile centre, and `keep(12 − 1.42) = 0.44 < 0.5` and
  `keep(18 − 1.42) = 0.18 < 0.2`. So a coarser level never lacks a blade the shader would draw.

**Shape.** The blade's centre line is a circular arc whose tip angle equals the lean angle
`a` (radians). At height fraction `v`:

    along = h (1 − cos(a v)) / a,    up = h sin(a v) / a        (arc length = h for any a)

- The width tapers as `(1 − v)^0.75`.
- The normal is `cross(side, tangent)`, rounded across the blade (a V section).
- The normal's sign is chosen once per blade, from the root. Choosing it per vertex lets the
  normal flip mid-blade, and interpolating opposite normals gives zero.

**Lean** is a 2-vector sum, clamped to 1.4 rad:
- *Rest splay:* 0.3–0.9 rad over the blade's flat side.
- *Mowing:* ±0.34 rad toward ±z, alternating in 1.1 m bands.
- *Wind:* a value-noise gust field scrolled along (0.8, 0.6) at 1.9 m/s (strength 0.12–1)
  plus a per-blade flutter `sin(3.3 t + φ)`.
- *Benders:* the walker's feet (r = 0.55 m) and the car's two axles (r = 1.05 m) push blades
  radially away:

      lean += normalize(p − c) · 1.4 · (1 − smoothstep(0.4 r, r, |p − c|))

**Mowing stripes.** A band's blades lean away from or toward the viewer, so they show their
lit faces or their shaded sides. Both the blades and the ground texture beyond them take the
shade

    1 + 0.09 · stripe(x) · (V_xz · ẑ)

so the stripes continue past the last blade. This is the "maintained lawn" look.

**Colour.** The blade albedo is the mean of the lawn texture, made greener:
- root 0.55× → tip 1.1× (light reaches the top of the sward);
- slightly drier tips;
- ±14 % variation per blade;
- AO `mix(0.45, 1, v^0.6)`.

Foliage shading adds back-lit transmission. Blades do not cast shadow-map shadows: at
1–4 cm per texel they would only alias. They are left out of SSAO for the same reason as
in Phase 4.

**Cost** (RTX 3060 Laptop, 1080p High): tour 91.2 fps vs 93.3 in Phase 5; the all-lawn view 0
runs at 53.7 vs 57.2 fps.

## 28. A NaN from a blade, and the guard against it

`pow(v, 0.6)` for the blade AO returned NaN at some pixels. With MSAA, a sample outside a thin
triangle is still shaded at the pixel centre, and `v` is extrapolated slightly below 0. The NaN
entered the HDR target, and from there:
- the reflection history (SSR samples the previous frame);
- refraction and bloom.

Within a few frames every glossy surface (wood, water, glass) was black, even in rooms with
no grass. The fix clamps `v`. In addition, `pbr.frag` now writes 0 for any NaN or Inf colour,
so a single bad pixel can never contaminate the history again (Section 13 dealt with the
same failure in the probes).

## 29. Shadow cache vs float noise

Phase 6's render interpolation blends the car pose of the last two physics steps by
`α = accumulator · 60`. A sleeping car has two identical poses, but `lerp(a, a, α)` is not
exactly `a` in float arithmetic. The pose flickered by about 1 µm, which changed the
dynamic-caster hash every frame and re-rendered a sun cascade (≈0.9 ms) for nothing.

There are two fixes:
1. `vehicleState()` returns the exact pose while the body sleeps.
2. The caster hash quantises positions to 0.1 mm and rotation columns to 10⁻⁵, far below
   what a shadow texel resolves.

The Shadows pass went from 0.84 ms back to 0.001 ms in a parked view.

## 30. Car stability: fixed steps and render interpolation

Physics runs at a fixed 60 Hz, independent of the frame rate, so the suspension stays stable.
At 90 fps, though, some frames contain one step and some none, so the car advances in a
1-0-1-1-0 pattern. That judder was 28.7 mm RMS (the second difference of the per-frame position).
- The renderer now shows the state blended between the last two steps:
  - translation by lerp, rotation by slerp, wheel frames the same way;
  - the camera follows the blended pose.
- Measured with `--garage` (RMS of the per-frame second difference):
  - car: 0.42 mm (28.7 mm without interpolation);
  - vertical: 0.03 mm;
  - chase camera: 0.19 mm.
- `--no-interp` shows the old behaviour for comparison.

## 31. Garage door safety edge

The door is a kinematic body (infinite mass). Moving it into the car would push the 2 t car
aside or lift it. Each step, before a door, gate or slider is moved, its collision shape is
tested at the new pose against the car body (Jolt `CollideShape`, 3 cm margin).
- If it would touch, the body stays where it is.
- The animator receives "obstructed" and runs the item back the way it came, like a real
  door's safety edge, and a toast says so.

`--garage` scripts the full sequence:
1. drive in and park;
2. close and reopen the door;
3. reverse until the car straddles the door line, then close the door onto it;
4. reverse out.

Results: the car moves 0.0 mm while the door closes or reopens, and 2.4 mm (settling) when the
door closes onto it. The door makes one obstruction stop and ends open.

## 32. Engine sound: granular resynthesis of recorded engine cycles (Phase 6 hotfix)

The first Phase 6 engine played four loops cut from ONE 6.2 s stationary rev clip, pitch
shifted by up to ~3.5x, plus a synthetic order layer. That is why it sounded synthetic: one
short loop was audibly repeated, stretched pitch moved the exhaust resonances (formants)
with it, the "load" layer was not an on-load recording, and the order layer buzzed. It is
replaced by the method production vehicle audio uses (Crankcase REV, Wwise / Unreal
granular engines): resynthesis from many recorded engine cycles.

**Engine orders.** A four-stroke V8 fires 4 times per crankshaft revolution, so the firing
frequency is `f = rpm / 15` Hz. One engine cycle (every cylinder fires once) is two
revolutions, `T = 120 / rpm` s. A cross-plane V8's exhaust also carries the half orders
(multiples of `rpm / 120`): the burble.

**Offline** (`tools/audio/build_engine_grains.py`), from six CC0 / CC BY recordings of four V8
engines (AMG S63, Corvette C5, Audi V8, Ford 5.0 V8 inside and behind the car;
`docs/ASSETS.md`):
1. Track the firing frequency of each usable segment with Viterbi over a salience map:
   - a comb of equally spaced lines, `mean_k S(k d) - mean_k S((k + 1/2) d)`, where `d` is
     the 1st order (`f / 4`) or the half order (`f / 8`) depending on the source; the
     second term rejects the sub-harmonic, so it cannot drop an octave; or
   - the firing line `S(f) + 0.7 S(2f) + 0.5 S(3f)`; or
   - a +-10 % search around firing-frequency anchors measured from the spectrum (for the
     fast free-rev decays).
   Which order the visible lines are was identified per source from physical constraints:
   idle speed, gear-shift ratios, a plausible redline.
2. Integrate the cycle phase, `phi(t) = integral of rpm(t) / 120 dt`. Every whole cycle gives
   a mark: centre, rpm, cycle length and local rms.
3. Sort the marks into banks:
   - `on`: full-load pulls and sustained throttle;
   - `off`: idle and closed-throttle decays (the rpm slope separates them in free revs);
   - `int`: the in-cabin pulls.
4. Equalise each source towards its bank's mean 1/3-octave spectrum (limited to +-6 dB), so
   that cycles from different recordings sit together.

Result: 887 cycles from 700 to 5,000 rpm.

**Runtime (`GrainVoice`, `src/audio/EngineSound.cpp`).** Each cycle of the target rpm:
1. **Choose a grain.** If the next recorded cycle of the previous grain is within 3.5 % of
   the target rpm, play it (92 %). The recording then plays on with its natural
   cycle-to-cycle variation. Otherwise pick at random among the 8 nearest cycles in rpm,
   excluding the last 6 used, so there is no loop to recognise.
2. **Align it (WSOLA).** Choose the offset `d` (+-1/4 cycle) that maximises the normalised
   cross-correlation between the new grain's first half and the previous grain's natural
   continuation in its own recording. Search on a 1/4-rate copy, then refine +-3 samples at
   the full rate. Overlapping grains are then in phase, so there is no comb filtering.
3. **Play it.** Two recorded cycles under a Hann window, resampled by
   `rate = T_rec / T_target`, which is typically 1 +- 3 %. Hop by one target cycle.
4. **Normalised overlap-add.** `y = sum(w_i g_i s_i) / max(sum w_i, 0.35)`. The Hann windows
   sum to 1 at a steady rpm; the division keeps the level steady while the hop changes.
   `g_i = 1 / rms_i` removes the recording levels, so loudness belongs to the mixer.

**Mixer.**
- On and off load: equal power, `sqrt(L)` and `sqrt(1 - L)` of the smoothed throttle.
- Outside a bank's recorded rpm range, the neighbouring bank fills in:
  - below the on-load recordings, the off-load cycle is brightened (`x + 1.1 (x - LP_900(x))`,
    about +6 dB above 900 Hz: combustion under load);
  - above the overrun recordings, the on-load cycle is dulled (`LP_1800`).
- Loudness: `(0.55 + 0.45 smoothstep(800, 6200, rpm)) (0.6 + 0.8 L)`, which is about 9 dB
  from a closed to a wide-open throttle.
- Interior (driver's seat camera): the exterior through the body (two one-pole low-passes at
  650 Hz plus a 90 Hz boost), with the in-cabin on-load cycles mixed in on load.
- Shifts: an upshift under load cuts the ignition for 110 ms (the load is forced to 0) with an
  exhaust crack. Downshifts and lift-offs above 3,000 rpm bring overrun crackle.
- Tyres and road, from the Jolt wheel telemetry:
  - rolling roar `~ (v / 30)^1.3`, deeper on the lawn, plus grass swish;
  - paving vs lawn from the contact body (the static box compound vs the height field);
  - squeal from the combined slip `hypot(longitudinal ratio, 1.2 x slip angle)` above about
    0.1, using two state-variable band-passes at 1.2 and 2.15 kHz;
  - wind `~ v^2`.

**Verification** (`--engine-sweep out.wav`, a drive cycle with launch, three gears, overrun,
cockpit, lawn and a slide):
- The spectrogram's harmonics follow `rpm / 15` through every phase, with a median
  firing-frequency error of 1.0 %.
- Levels: idle about -27 dBFS, full-load pulls about -11, the 110 ms ignition cut dips about
  8 dB, and the cabin removes about 25 dB in the 0.9-3 kHz band.
- The whole mix costs about 1 % of one core.

**Gearbox.** Jolt's automatic transmission went to neutral when coasting, so the box is
manual, shifted in code like a 9-speed MCT:
- Up-shift at `2300 + 3900 t²` rpm (t = throttle).
- Down-shift at 3000 rpm under kick-down, else at `1250 + 1750 t`.
- Launch clutch slip; traction control on longitudinal slip > 0.12.

So the rpm, and with it the pitch, rises and falls through the gears. `--engine-sweep
out.wav` renders a scripted sweep, and `--record` writes the engine track next to the frames
(`engine.wav`), which `encode_video.py` muxes into the video.

## 33. Chase camera collision and the first frame in the car (Phase 6 hotfix)

**Symptom.** On the first entry, the chase camera started 6.3 m behind the parked car. That
is inside the garage (the car stands nose-out in front of the door), under the door header,
and the view showed the dark inside of the garage. The camera then sprang out over the next
second. `m_camInit` was never reset, so later entries sprang in from a stale position.

**Fix.**
- **Collision.** Each frame a 0.3 m sphere is swept with Jolt `CastShape` from a pivot 1.55 m
  above the car to the spring position, against everything but the car body (walls, the
  kinematic doors and gates, terrain from below with back faces on). The camera goes to
  `pivot + seg * max(0, hit * |seg| - 0.05) / |seg|`:
  - the pull-in is immediate, so there is never a frame inside geometry;
  - the spring keeps the free position, so the camera eases back out when the obstacle is
    passed.
- **Camera-only volume.** The garage bay is a camera-only volume while the car is outside it:
  through the open door the camera would otherwise sit under the header. The test is a
  segment against an AABB grown by the sphere radius (slab test, entry fraction `t0`). It is
  skipped when the pivot is inside the grown box, i.e. the car is at or in the door.
- **Entry.** Getting in resets the chase state and computes the camera from the car's
  current transform in the same frame (`updateCamera(0)`), so the first driving frame
  already has the correct view.
- **History.** `Renderer::cameraCut()` invalidates the screen-space-reflection history for
  one frame: `prevViewProj` is a matrix that maps every point to `x = 10`, off screen, so
  SSR finds no reprojected sample. It also resets the eye adaptation. This is a film cut,
  not a fade.
- Exiting the car and toggling the cockpit view use the same cut.

**Verification** (`--entrytest`, frame by frame after pressing E):
- Car on the driveway, door closed: the first frame is behind the car, clear of the house.
- Door open: the camera stops in front of the bay.
- Car parked inside: the camera starts outside the open door, looking into the bay.
- `--garage`: chase-camera judder 0.18 mm RMS. The camera pulls in only while the door
  closes between it and the car.

## 34. Paving edges: terrain flush with the paving (Phase 6 hotfix)

**Symptom.** Driving off the paved forecourt or driveway, the car dropped hard.

**Cause.** The cause is the visible ground, not the physics:
- The forecourt and entrance court are paved at y = 0, but the estate lawn beside them lies
  at -0.15 m. That is a 15-18 cm vertical step hidden by the grass.
- The suspension could droop only `g / (2 pi f)^2 = 0.086 m` at 1.7 Hz.
- So the wheels hung in the air and the body free-fell (vy -0.68 m/s), then struck the
  lawn (16-25 m/s^2).

**Fix.** Within 0.3 m of any paved rectangle (entrance court, forecourt, driveway),
`worldHeight` lifts the terrain to 1.5 cm below the paving: a realistic turf edge. It then
feathers back to the natural ground by `1 - smoothstep(0.3, 2.8, d)`, a grade of about 6 %.
Render mesh, Jolt height field, grass and object placement all read this one function.

The vehicle is unchanged. A longer droop travel (+6 cm with a matching negative preload) was
tried. It helped the edges only marginally, and it changed how the parked car reacts when the
garage door closes onto it (66 mm instead of 3 mm), so it was reverted.

**Verification** (`--edgetest`, six scripted crossings at 5 m/s, gravity and collisions
untouched):
- Off the forecourt: min vy -0.24 m/s (was -0.68), peak 3.7 m/s^2.
- Lawn back up onto the forecourt: peak 4.7 m/s^2 (was 25.1).
- Driveway edges: 5.0-6.9 m/s^2.
- The few remaining frames with one wheel at full droop are on the gently undulating lawn
  (+-2 cm), not at an edge.
