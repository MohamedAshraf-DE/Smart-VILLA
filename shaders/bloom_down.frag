// Bloom downsample (Jimenez, "Next generation post processing in Call of Duty: AW", 2014):
// 13-tap filter that avoids the blocky artefacts of a simple 2x2 box.
// The first pass uses a Karis average (weights 1/(1+luma)) so single very bright pixels
// (sun glints) cannot create flickering "fireflies".
layout(binding = 0) uniform sampler2D uSource;
uniform vec2 uSrcTexel;
uniform int  uKarisAverage;
in vec2 vUV;
layout(location = 0) out vec3 outColor;

float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
float karis(vec3 c) { return 1.0 / (1.0 + luma(c)); }

void main() {
    vec2 t = uSrcTexel;
    vec3 a = texture(uSource, vUV + t * vec2(-2,  2)).rgb;
    vec3 b = texture(uSource, vUV + t * vec2( 0,  2)).rgb;
    vec3 c = texture(uSource, vUV + t * vec2( 2,  2)).rgb;
    vec3 d = texture(uSource, vUV + t * vec2(-2,  0)).rgb;
    vec3 e = texture(uSource, vUV).rgb;
    vec3 f = texture(uSource, vUV + t * vec2( 2,  0)).rgb;
    vec3 g = texture(uSource, vUV + t * vec2(-2, -2)).rgb;
    vec3 h = texture(uSource, vUV + t * vec2( 0, -2)).rgb;
    vec3 i = texture(uSource, vUV + t * vec2( 2, -2)).rgb;
    vec3 j = texture(uSource, vUV + t * vec2(-1,  1)).rgb;
    vec3 k = texture(uSource, vUV + t * vec2( 1,  1)).rgb;
    vec3 l = texture(uSource, vUV + t * vec2(-1, -1)).rgb;
    vec3 m = texture(uSource, vUV + t * vec2( 1, -1)).rgb;
    if (uKarisAverage == 1) {
        vec3 g0 = (a + b + d + e) * 0.25, g1 = (b + c + e + f) * 0.25;
        vec3 g2 = (d + e + g + h) * 0.25, g3 = (e + f + h + i) * 0.25, g4 = (j + k + l + m) * 0.25;
        float w0 = karis(g0) * 0.125, w1 = karis(g1) * 0.125, w2 = karis(g2) * 0.125, w3 = karis(g3) * 0.125, w4 = karis(g4) * 0.5;
        outColor = (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3 + g4 * w4) / (w0 + w1 + w2 + w3 + w4);
    } else {
        outColor = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;
    }
    outColor = max(outColor, vec3(0.0));
}
