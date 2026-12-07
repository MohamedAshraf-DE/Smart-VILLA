layout(binding = 0) uniform sampler2D uAtlas;   // R8 glyph coverage (white texel at 0,0 for panels)
in vec2 vUV;
in vec4 vColor;
layout(location = 0) out vec4 outColor;

void main() {
    float a = texture(uAtlas, vUV).r * vColor.a;
    outColor = vec4(vColor.rgb * a, a);   // premultiplied alpha
}
