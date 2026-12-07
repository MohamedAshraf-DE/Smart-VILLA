// Full-screen triangle generated from gl_VertexID (no vertex buffer needed).
// Covers clip space with one oversized triangle, which avoids the diagonal seam of a quad.
out vec2 vUV;

void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);   // (0,0) (2,0) (0,2)
    vUV = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
