// Final HDR -> display conversion:
//   1. add bloom (energy-conserving mix)
//   2. exposure (manual, or auto: computed by exposure.comp from the luminance histogram)
//   2b. colour grade in linear light: white balance, contrast (log space), saturation
//   3. tone mapping curve (compresses unlimited HDR range into 0..1)
//   4. linear -> sRGB transfer function (the display expects gamma-encoded values)
//   5. tiny dither so 8-bit output does not band in smooth gradients (sky, walls)
layout(binding = 0) uniform sampler2D uHDR;
layout(binding = 1) uniform sampler2D uBloom;
layout(std430, binding = 8) readonly buffer Exposure { float adaptedLog2; float targetLog2; float autoExposure; float measuredLog2; };
uniform float uBloomStrength;
uniform int uTemporal;
uniform float uExposureEV;       // compensation in stops
uniform int   uAutoExposure;
uniform float uManualExposure;
uniform vec3  uWhiteBalance;      // per-channel gain
uniform vec4  uGrade;             // x contrast, y saturation
uniform int   uOperator;          // 0 none (clamp), 1 Reinhard, 2 ACES (Hill fit), 3 AgX
uniform int   uRawDebug;          // 1: debug view, skip exposure / tone curve
uniform float uVignette;
layout(binding = 2) uniform sampler2D uDepth;
uniform vec4  uDof;               // Phase 9.1: x focus distance (m), y largest blur radius (px, 0 = off), zw depth -> metres
uniform vec3  uWake;              // Phase 7 wake-up: x eyelid closure 0..1, y dim 0..1, z blur radius (px)
layout(binding = 3) uniform sampler2D uScene;   // Phase 10: the sharp frame with mipmaps
uniform vec4  uLens;              // Phase 10: x rain on the lens 0..1, y time (s), z air speed 0..1, w 1 = allowed
in vec2 vUV;
layout(location = 0) out vec4 outColor;

vec3 acesFitted(vec3 v) {
    // Stephen Hill's fit of the ACES RRT+ODT, including the sRGB <-> ACEScg matrices
    const mat3 inM = mat3(0.59719, 0.07600, 0.02840, 0.35458, 0.90834, 0.13383, 0.04823, 0.01566, 0.83777);
    const mat3 outM = mat3(1.60475, -0.10208, -0.00327, -0.53108, 1.10813, -0.07276, -0.07367, -0.00605, 1.07602);
    v = inM * v;
    vec3 a = v * (v + 0.0245786) - 0.000090537;
    vec3 b = v * (0.983729 * v + 0.4329510) + 0.238081;
    return clamp(outM * (a / b), 0.0, 1.0);
}

// AgX (Troy Sobotka) - minimal polynomial approximation by Benjamin Wrensch.
// Desaturates very bright colours gracefully instead of shifting hues (good for archviz).
vec3 agxContrast(vec3 x) {
    vec3 x2 = x * x, x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}
vec3 agx(vec3 c) {
    const mat3 inM = mat3(0.842479062253094, 0.0423282422610123, 0.0423756549057051,
                          0.0784335999999992, 0.878468636469772, 0.0784336,
                          0.0792237451477643, 0.0791661274605434, 0.879142973793104);
    const mat3 outM = mat3(1.19687900512017, -0.0528968517574562, -0.0529716355144438,
                           -0.0980208811401368, 1.15190312990417, -0.0980434501171241,
                           -0.0990297440797205, -0.0989611768448433, 1.15107367264116);
    const float minEv = -12.47393, maxEv = 4.026069;
    c = inM * max(c, vec3(1e-10));
    c = clamp((log2(c) - minEv) / (maxEv - minEv), 0.0, 1.0);
    c = agxContrast(c);
    c = outM * c;
    return clamp(pow(max(c, vec3(0.0)), vec3(2.2)), 0.0, 1.0);   // AgX output is display-referred, back to linear
}

vec3 linearToSRGB(vec3 c) {
    c = clamp(c, 0.0, 1.0);
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}

float hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }

float metres(vec2 uv) { return uDof.w / (texture(uDepth, uv).r * 2.0 - 1.0 + uDof.z); }
float blurAt(float z) { return uDof.y * clamp(abs(z - uDof.x) / max(z, 0.1) * 1.15 - 0.06, 0.0, 1.0); }

// Phase 10: rain on the lens of the chase camera. Each cell of a screen grid holds at most one drop,
// which lands, stays a few seconds, creeps outwards in the airstream and dries up. A drop is a strong
// little lens: it shows the scene upside down, blurred, with a dark rim. xy = direction from the
// drop's centre (1 at the edge), z coverage, w radius in screen heights.
vec4 lhash(vec2 p, float s) { vec4 q = fract(vec4(p.xyxy) * vec4(0.1031, 0.1030, 0.0973, 0.1099) + s * 0.137); q += dot(q, q.wzxy + 33.33); return fract((q.xxyz + q.yzzw) * q.zywx); }
vec4 lensLayer(vec2 p, vec2 mid, float cells, float share, float seed) {
    vec2 q = p * cells, id = floor(q), f = fract(q) - 0.5;
    vec4 h = lhash(id, seed);
    float life = uLens.y * (0.10 + 0.14 * h.x) * (1.0 + uLens.z) + h.y * 23.0, n = floor(life), a = fract(life);
    vec4 g = lhash(id + n * 7.3, seed + 3.1);
    if (g.x > share * uLens.x) return vec4(0.0);
    float r = mix(0.07, 0.27, g.y * g.y) * smoothstep(0.0, 0.03, a) * (1.0 - smoothstep(0.55, 1.0, a) * 0.85);
    vec2 out_ = (id + 0.5) / cells - mid;
    float ol = max(length(out_), 0.05);
    out_ /= ol;
    vec2 c = (g.zw - 0.5) * 0.42 + out_ * 0.16 * uLens.z * a;
    vec2 d = f - c;
    // blown along the glass at speed: longer away from the centre of the picture
    float along = dot(d, out_), stretch = 1.0 + uLens.z * smoothstep(0.15, 0.8, ol) * 0.9;
    d += out_ * along * (1.0 / stretch - 1.0);
    d /= r * (1.0 + 0.13 * (sin(atan(d.y, d.x) * 2.0 + g.z * 6.28) + 0.6 * sin(atan(d.y, d.x) * 3.0 + g.w * 6.28)) * (1.0 - 0.5 * uLens.z));
    float l = length(d);
    return l < 1.0 ? vec4(d, 1.0 - smoothstep(0.80, 1.0, l), r / cells) : vec4(0.0);
}
vec3 lensDrops(vec3 c) {
    vec2 sz = vec2(textureSize(uHDR, 0)), p = vUV * vec2(sz.x / sz.y, 1.0), mid = vec2(0.5 * sz.x / sz.y, 0.5);
    vec4 d = lensLayer(p, mid, 6.0, 0.17, 1.0);
    if (d.z <= 0.0) d = lensLayer(p + 0.37, mid + 0.37, 13.0, 0.13, 2.0);
    if (d.z <= 0.0) d = lensLayer(p + 0.11, mid + 0.11, 31.0, 0.10, 4.0);
    if (d.z <= 0.0) return c;
    float l = length(d.xy);
    vec2 uv = vUV - d.xy * (0.09 + 0.16 * l * l) * vec2(sz.y / sz.x, 1.0) * (1.0 + d.w * 8.0);
    uv = 0.5 - abs(0.5 - abs(uv));     // mirrored at the border
    vec3 s = textureLod(uScene, uv, 2.6).rgb;
    s *= mix(1.06, 0.58, smoothstep(0.55, 1.0, l));
    return mix(c, s, d.z * 0.85);
}

void main() {
    vec3 c = texture(uHDR, vUV).rgb;
    if (uRawDebug == 1) { outColor = vec4(linearToSRGB(c), 1.0); return; }
    // Bounded display detail boost, never fed back into the temporal history.
    if (uTemporal != 0 && uWake.z <= 0.5) {
        vec3 avg = 0.25 * (textureOffset(uHDR, vUV, ivec2(-1, 0)).rgb +
                           textureOffset(uHDR, vUV, ivec2(1, 0)).rgb +
                           textureOffset(uHDR, vUV, ivec2(0, -1)).rgb +
                           textureOffset(uHDR, vUV, ivec2(0, 1)).rgb);
        float strength = texture(uHDR, vUV).a < 0.0 ? 0.20 : 0.38;
        c += clamp(strength * (c - avg), -0.12 * c, 0.12 * c);
    }
    if (uWake.z > 0.5) {   // waking eyes do not focus yet: a 16-tap golden-angle disc blur
        vec2 px = 1.0 / vec2(textureSize(uHDR, 0));
        vec3 acc = c;
        for (int i = 1; i < 16; ++i) {
            float r = sqrt(float(i) / 15.0) * uWake.z, a = float(i) * 2.39996;
            acc += texture(uHDR, vUV + vec2(cos(a), sin(a)) * r * px).rgb;
        }
        c = acc / 16.0;
    }
    if (uDof.y > 0.3) {
        // a gathering disc (golden angle): every sample counts where its own blur reaches this
        // pixel; what lies behind a sharp edge never bleeds over it
        vec2 px = 1.0 / vec2(textureSize(uHDR, 0));
        float z = metres(vUV), own = blurAt(z), sum = 1.0;
        vec3 acc = c;
        for (int i = 1; i <= 30; ++i) {
            float r = sqrt(float(i) / 30.0) * uDof.y, a = float(i) * 2.39996;
            vec2 uv = vUV + vec2(cos(a), sin(a)) * r * px;
            float zi = metres(uv), b = blurAt(zi);
            float k = smoothstep(r - 1.2, r + 0.4, zi > z ? min(b, own) : b);
            acc += texture(uHDR, uv).rgb * k;
            sum += k;
        }
        c = acc / sum;
    }
    if (uLens.x * uLens.w > 0.01) c = lensDrops(c);
    c = mix(c, texture(uBloom, vUV).rgb, uBloomStrength);

    float exposure = uAutoExposure == 1 ? autoExposure : uManualExposure;
    c *= exposure * exp2(uExposureEV);

    // colour grade (after exposure, so "middle grey" is 0.18)
    c *= uWhiteBalance;
    float lum = max(dot(c, vec3(0.2126, 0.7152, 0.0722)), 1e-6);
    float graded = 0.18 * exp2((log2(lum / 0.18)) * uGrade.x);   // contrast pivots around middle grey
    c *= graded / lum;
    float lum2 = dot(c, vec3(0.2126, 0.7152, 0.0722));
    c = max(mix(vec3(lum2), c, uGrade.y), 0.0);

    if (uOperator == 1) c = c / (1.0 + c);
    else if (uOperator == 2) c = acesFitted(c);
    else if (uOperator == 3) c = agx(c);

    vec2 d = vUV - 0.5;
    c *= mix(1.0, smoothstep(0.85, 0.2, length(d)), uVignette);
    if (uWake.x > 0.001 || uWake.y > 0.001) {
        // the open eye is an ellipse, wide (0.85 x the width) and (1 - closure) x 0.75 x the
        // height tall; its edge fades over the outer 16 % of the radius (soft lids, lashes).
        // Closed lids are not black in a bright room: a dim, even, warm glow comes through them.
        vec2 sz = vec2(textureSize(uHDR, 0));
        vec2 q = (vUV - 0.5) * sz / vec2(0.85 * sz.x, max((1.0 - uWake.x) * 0.75 * sz.y, 1e-3));
        float open = 1.0 - smoothstep(0.84, 1.0, length(q));
        if (uWake.x > 0.995) open = 0.0;
        vec3 lid = vec3(0.010, 0.0035, 0.0025);   // after exposure: the room's light, diffused through skin
        c = mix(lid, c, open) * (1.0 - uWake.y);
    }

    vec3 s = linearToSRGB(c);
    s += (hash(gl_FragCoord.xy) + hash(gl_FragCoord.xy + 17.0) - 1.0) / 255.0;   // triangular dither
    outColor = vec4(s, 1.0);
}
