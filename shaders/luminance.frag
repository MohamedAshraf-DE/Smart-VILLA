// Auto-exposure metering: log2 luminance of the HDR image (geometric mean is robust to
// small very bright areas such as the sun), centre-weighted like a camera meter.
// R = weight * log2(L), G = weight; after mip-mapping to 1x1, average = exp2(R/G).
layout(binding = 0) uniform sampler2D uHDR;
in vec2 vUV;
layout(location = 0) out vec2 outValue;

void main() {
    vec3 c = texture(uHDR, vUV).rgb;
    float L = max(dot(c, vec3(0.2126, 0.7152, 0.0722)), 1e-4);
    vec2 d = (vUV - 0.5) * vec2(1.6, 1.0);
    float w = mix(0.25, 1.0, exp(-dot(d, d) * 6.0));
    outValue = vec2(log2(L) * w, w);
}
