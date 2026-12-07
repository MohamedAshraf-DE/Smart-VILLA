// Bloom upsample: 3x3 tent filter, added (additive blending) onto the next larger mip.
layout(binding = 0) uniform sampler2D uSource;
uniform vec2 uRadius;   // filter radius in UV units
in vec2 vUV;
layout(location = 0) out vec3 outColor;

void main() {
    vec2 r = uRadius;
    vec3 s = texture(uSource, vUV).rgb * 4.0;
    s += (texture(uSource, vUV + vec2(-r.x, 0)).rgb + texture(uSource, vUV + vec2(r.x, 0)).rgb +
          texture(uSource, vUV + vec2(0, -r.y)).rgb + texture(uSource, vUV + vec2(0, r.y)).rgb) * 2.0;
    s += texture(uSource, vUV + vec2(-r.x, -r.y)).rgb + texture(uSource, vUV + vec2(r.x, -r.y)).rgb +
         texture(uSource, vUV + vec2(-r.x, r.y)).rgb + texture(uSource, vUV + vec2(r.x, r.y)).rgb;
    outColor = s / 16.0;
}
