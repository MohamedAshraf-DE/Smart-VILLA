// Dithered LOD cross-fade (refinement pass). Around each LOD switch distance both levels are
// drawn: the incoming one keeps the pixels whose screen-space noise is below the fade
// fraction f, the outgoing one the others, so together they cover every pixel exactly once
// while the silhouette, density and shading blend over a few metres instead of popping.
// Code per instance (normalMat[3][3]): 1 = no fade; [0,1) = incoming with f; (-2,-1] =
// outgoing with f = -1 - code. The depth pre-pass and the shading pass use the same test.
float lodNoise(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }   // interleaved gradient noise
bool lodDiscard(float code) {
    if (code >= 1.0) return false;
    float n = lodNoise(gl_FragCoord.xy);
    return code >= 0.0 ? n >= code : n < -1.0 - code;
}
bool lodDiscardShadow(float code) {   // shadow maps: hard switch at the middle of the fade
    if (code >= 1.0) return false;
    return code >= 0.0 ? code < 0.5 : -1.0 - code >= 0.5;
}
