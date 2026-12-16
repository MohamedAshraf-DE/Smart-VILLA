// Blur vector of a pixel (px, half the streak to each side): the motion vector scaled to the shutter
// time and limited in length. The sky has no vector of its own, its motion is the camera's turn.
vec2 blurVector(ivec2 p) {
    vec4 m = texelFetch(uMotion, p, 0);
    vec2 v = m.xy;
    if (m.w == 0.0) {
        vec2 uv = (vec2(p) + 0.5) * uScreen.zw;
        vec3 ray = (uInvProj * vec4(2.0 * uv - 1.0, -1.0, 1.0)).xyz;
        vec4 old = uPrevViewProj * vec4(mat3(uInvView) * ray, 0.0);
        v = old.w > 1e-6 ? (0.5 + 0.5 * old.xy / old.w - uv) * uScreen.xy : vec2(0.0);
    }
    v *= 0.5 * uScale;
    float l = length(v);
    return l > uMaxPx ? v * (uMaxPx / l) : v;
}
