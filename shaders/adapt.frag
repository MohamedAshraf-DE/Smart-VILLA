// Temporal eye adaptation: exponential approach of the adapted luminance towards the
// measured scene luminance, frame-rate independent: k = 1 - exp(-dt * speed).
layout(binding = 0) uniform sampler2D uLumMips;
layout(binding = 1) uniform sampler2D uPrevious;
uniform float uMaxLevel;
uniform float uDeltaTime;
uniform float uSpeedUp;     // adapt faster to brighter scenes (like the human eye)
uniform float uSpeedDown;
uniform int   uReset;
layout(location = 0) out float outLum;

void main() {
    vec2 v = textureLod(uLumMips, vec2(0.5), uMaxLevel).rg;
    float measured = exp2(v.x / max(v.y, 1e-6));
    float prev = texelFetch(uPrevious, ivec2(0), 0).r;
    if (uReset == 1 || !(prev > 0.0) || isinf(prev)) { outLum = measured; return; }
    float speed = measured > prev ? uSpeedUp : uSpeedDown;
    outLum = prev + (measured - prev) * (1.0 - exp(-uDeltaTime * speed));
}
