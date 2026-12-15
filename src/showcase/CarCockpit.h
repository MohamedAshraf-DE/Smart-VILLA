#pragma once
// Phase 8: the car's cabin, seen from the driver's seat.
//
// The imported Mercedes-AMG GT 63 is an exterior model: its cabin is empty (the inside of
// the body panels and the tops of the wheels show through the windows). This builds a
// procedural interior under the car node, in model space (x left, y up from the road,
// z forward; the driver sits on the +X side):
//
//   dashboard   extruded profiles: a hooded binnacle over the instrument cluster in front
//               of the driver, the centre and passenger dash, firewall and footwells
//   steering    a column fixed to the dash and a rim + spokes + hub + paddles that turn
//               with the front wheels (steering ratio 13:1, as the physical wheel angle)
//   cluster     a backlit face (speedometer 0-320 km/h, tachometer 0-8000 rpm with the
//               red line, both baked on the CPU with the system font), two needles, a
//               3-digit speed read-out, the gear (P R N 1-9) and the lights / hand-brake
//               lamps; the needles sweep once when the ignition comes on
//   cabin       seats, door cards, centre console, headliner, rear bench, parcel shelf,
//               centre screen, air vents and the rear-view mirror
//
// Everything is ordinary scene geometry with PBR materials, drawn by the normal renderer
// (shadows, SSAO, image-based light), so it also shows through the windows from outside.
#include "render/Material.h"
#include "scene/SceneNode.h"

#include <glm/glm.hpp>

namespace sv {

class TextureCache;

struct CockpitInput {
    bool ignition = false;       // the driver is in the car (cluster lit, needles live)
    float speedKmh = 0.0f;       // signed
    float rpm = 0.0f;
    int gear = 0;                // <0 R, 0 N, >0 forward gear
    float steerDeg = 0.0f;       // front-wheel steering angle, + = right
    bool lights = false, handBrake = false;
    float ambient = 0.0f;        // interior lights, 0..1 as they fade: ambient LED strips
    float dome = 0.0f;           //   and the map / dome lamps in the headliner
    float dark = 0.0f;           // 0 in daylight .. 1 at night (the LED strips dim by day)
};

class CarCockpit {
public:
    // Driver's eye at rest (model space) and the steering ratio (rim angle / wheel angle).
    static constexpr float kEyeX = 0.37f, kEyeY = 1.09f, kEyeZ = -0.10f;
    // colour of the ambient LED strips (and of the cabin light they throw), linear RGB
    static glm::vec3 ambientColor() { return {0.12f, 0.42f, 1.0f}; }
    static constexpr float kSteeringRatio = 13.0f;

    // textures: when given, the cabin parts modelled in Blender (assets/models/car_cabin:
    // steering wheel, rear-view mirror, turbine vents; tools/blender/build_cabin_parts.py) and
    // the leather grain maps are used; without them (or the files) the procedural parts stay
    bool build(SceneNode* car, TextureCache* textures = nullptr);
    bool built() const { return m_root != nullptr; }
    void update(float dt, const CockpitInput& in);
    // the driver's backrest and head rest (hidden while the camera glides through them)
    void setDriverSeatVisible(bool on) { if (m_driverSeat) m_driverSeat->visible = on; }
    // seat raised by 'lift' m: the steering column is raised a third of that so the rim
    // stays above the instruments from the higher eye point
    void setSeatLift(float lift) { if (m_column) m_column->transform.position.y = kColumnY + 0.36f * lift; }
    static constexpr float kColumnY = 0.835f;

    // telemetry for the tests: what the instruments show right now
    float speedNeedleDeg() const { return m_speedDeg; }   // clockwise from 12 o'clock
    float tachNeedleDeg() const { return m_tachDeg; }
    float rimDeg() const { return m_rimDeg; }             // + = clockwise as the driver sees it
    char gearGlyph() const { return m_gearChar; }
    int shownSpeed() const { return m_shownSpeed; }

private:
    SceneNode* m_root = nullptr;
    SceneNode* m_rim = nullptr;
    SceneNode* m_column = nullptr;
    SceneNode* m_driverSeat = nullptr;
    SceneNode* m_speedNeedle = nullptr;
    SceneNode* m_tachNeedle = nullptr;
    SceneNode* m_digit[3] = {nullptr, nullptr, nullptr};
    SceneNode* m_gear = nullptr;
    SceneNode* m_lampLights = nullptr;
    SceneNode* m_lampBrake = nullptr;
    MaterialPtr m_digitMat[3], m_gearMat, m_face, m_needle, m_screen, m_lampMatL, m_lampMatB;
    MaterialPtr m_ambientMat, m_domeMat;   // interior lights: LED strips, map / dome lamp lenses
    float m_speedDeg = -125.0f, m_tachDeg = -125.0f, m_rimDeg = 0.0f;
    float m_backlight = 0.0f;     // 0 off .. 1 lit (fades with the ignition)
    float m_sweep = -1.0f;        // ignition-on needle sweep time (s), <0 = none
    bool m_wasOn = false;
    char m_gearChar = 'P';
    int m_shownSpeed = 0;
};

} // namespace sv
