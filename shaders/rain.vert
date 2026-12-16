// Phase 7: falling rain as camera-facing streaks, instanced with no vertex data.
// Every drop is a hash of its instance id: a fixed start point in a 40 x 24 x 40 m box,
// falling at 6.5-10 m/s (terminal speed of 1-3 mm drops) and drifting with the wind; the
// box wraps around the camera (mod), so the rain is infinite at a fixed cost. A streak is
// the distance the drop moves relative to the camera during ~1/30 s (motion blur), so
// walking or driving tilts and lengthens the streaks. Drops under a roof (rain cover map),
// inside the car or underground are collapsed to nothing.
#include "common/frame.glsl"
#include "common/weather.glsl"

uniform vec3 uBox;            // wrap box (m)
uniform float uDrops;         // drops drawn at full rain
out vec2 vQuad;
out float vAlpha;
out vec3 vLamp;                // Phase 9.1: headlights and tail lamps in the drop

uint ihash(uint x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
}
float rnd(uint id, uint k) { return float(ihash(id * 4u + k) & 0xffffffu) / 16777216.0; }

void main() {
    uint id = uint(gl_InstanceID);
    vec2 q = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
    vAlpha = 0.0;
    vLamp = vec3(0.0);
    vQuad = q;
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
    if (float(id) >= uDrops * uWeather.x) return;   // lighter rain: fewer drops

    float t = uWeather.w;
    vec3 r = vec3(rnd(id, 0u), rnd(id, 1u), rnd(id, 2u));
    float speed = 6.5 + 3.5 * rnd(id, 3u);
    float gust = 0.75 + 0.25 * sin(t * 0.37 + r.x * 2.0);
    vec3 vel = vec3(1.7 * gust, -speed, 0.9 * gust);   // wind from the sea, slightly varying
    vec3 cam = uCamPos.xyz;
    vec3 p = r * uBox + vel * t;
    vec3 rel = mod(p - cam + 0.5 * uBox, uBox) - 0.5 * uBox;
    rel.y += 0.15 * uBox.y;                           // more of the box above the eye than below
    p = cam + rel;
    float dist = length(rel);
    if (dist < 0.35) return;
    if (rainExposure(p) < 0.5) return;               // under a roof, a tree or the ground
    if (inCarBody(p)) return;                         // inside the car

    vec3 vRel = vel - uWeather2.xyz;                  // as the camera sees it
    float len = clamp(length(vRel) / 30.0, 0.15, 1.5);
    vec3 axis = vRel / max(length(vRel), 1e-3);
    vec3 toCam = (cam - p) / dist;
    vec3 side = cross(axis, toCam);
    float sl = length(side);
    if (sl < 1e-3) return;
    side /= sl;
    // ~2.5 mm wide (a 2 mm drop, slightly blurred), never thinner than ~0.8 pixel (then
    // fainter instead: the same coverage)
    float pixel = dist * 2.0 / (uProj[1][1] * uScreen.y);
    float width = max(0.0025, pixel * 0.8);
    vec3 wp = p + axis * (q.y - 0.5) * len + side * (q.x - 0.5) * width;
    gl_Position = uViewProj * vec4(wp, 1.0);
    float far = 1.0 - smoothstep(0.55, 1.0, length(rel.xz) / (0.5 * uBox.x));
    vAlpha = (0.0025 / width) * far * smoothstep(mix(0.35, 0.9, uCarInfo.z), mix(1.2, 3.0, uCarInfo.z), dist);
    if (uCarInfo.w > 0.0 && uCarInfo.x > 0.5) {
        vec3 l = (uCarFrame * vec4(p, 1.0)).xyz;
        for (float s = -1.0; s < 2.0; s += 2.0) {
            vec3 f = l - vec3(0.72 * s, 0.70, 2.42), b = l - vec3(0.73 * s, 0.86, -2.46);
            float rf = length(f), rb = length(b);
            vLamp += vec3(0.92, 0.96, 1.0) * 7.0 * smoothstep(0.90, 0.995, f.z / max(rf, 1e-3)) / (1.0 + 0.06 * rf * rf);
            vLamp += vec3(1.0, 0.05, 0.03) * 2.6 * max(-b.z / max(rb, 1e-3), 0.0) / (1.0 + 1.6 * rb * rb);
        }
        vLamp *= uCarInfo.w;
    }
}
