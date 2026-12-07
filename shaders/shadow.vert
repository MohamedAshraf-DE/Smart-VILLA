// Sun shadow-map pass: renders depth as seen from the sun (orthographic projection).
layout(location = 0) in vec3 aPosition;
layout(location = 2) in vec2 aUV;

uniform mat4 uLightViewProj;
uniform mat4 uModel;

out VS_OUT {
    vec3 worldPos;
    vec3 normal;
    vec4 tangent;
    vec2 uv;
} vs;

void main() {
    vs.uv = aUV;
    vs.worldPos = vec3(0.0);
    vs.normal = vec3(0.0, 1.0, 0.0);
    vs.tangent = vec4(1.0, 0.0, 0.0, 1.0);
    gl_Position = uLightViewProj * uModel * vec4(aPosition, 1.0);
}
