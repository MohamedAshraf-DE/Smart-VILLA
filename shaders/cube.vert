// Renders a unit cube around the origin for cube-map generation (6 faces, 90 deg FOV).
layout(location = 0) in vec3 aPosition;
uniform mat4 uCubeViewProj;
out vec3 vLocal;

void main() {
    vLocal = aPosition;
    gl_Position = uCubeViewProj * vec4(aPosition, 1.0);
}
