// 4x4 blur matching the noise tile size, weighted by depth similarity so occlusion
// does not bleed across object silhouettes.
layout(binding = 0) uniform sampler2D uAO;
layout(binding = 1) uniform sampler2D uDepth;
uniform vec4 uScreenInfo;   // xy = 1/size, z = near, w = far
in vec2 vUV;
layout(location = 0) out float outAO;

float linearDepth(float d) {
    float z = d * 2.0 - 1.0;
    return 2.0 * uScreenInfo.z * uScreenInfo.w / (uScreenInfo.w + uScreenInfo.z - z * (uScreenInfo.w - uScreenInfo.z));
}

void main() {
    float centerZ = linearDepth(texture(uDepth, vUV).r);
    float sum = 0.0, wsum = 0.0;
    for (int x = -2; x < 2; ++x)
        for (int y = -2; y < 2; ++y) {
            vec2 uv = vUV + (vec2(x, y) + 0.5) * uScreenInfo.xy;
            float z = linearDepth(texture(uDepth, uv).r);
            float w = 1.0 / (1e-3 + abs(z - centerZ) * 8.0);
            sum += texture(uAO, uv).r * w;
            wsum += w;
        }
    outAO = sum / wsum;
}
