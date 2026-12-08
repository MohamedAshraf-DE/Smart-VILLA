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
