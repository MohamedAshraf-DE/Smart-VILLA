// Jolt Physics integration. Structure follows Jolt's HelloWorld sample (layers, allocators,
// job system) and its VehicleConstraintTest / CharacterVirtualTest samples (vehicle
// set-up, driver input, character update with stair walking).
#include "physics/PhysicsWorld.h"

#include "anim/Animator.h"
#include "core/Log.h"

#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Vehicle/VehicleCollisionTester.h>
#include <Jolt/Physics/Vehicle/VehicleConstraint.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <thread>

namespace sv {

using namespace JPH;

namespace {
namespace Layers {
constexpr ObjectLayer NON_MOVING = 0;
constexpr ObjectLayer MOVING = 1;
constexpr ObjectLayer NUM = 2;
}
namespace BPLayers {
constexpr BroadPhaseLayer NON_MOVING(0);
constexpr BroadPhaseLayer MOVING(1);
constexpr uint NUM = 2;
}

class BPLayerInterface final : public BroadPhaseLayerInterface {
public:
    uint GetNumBroadPhaseLayers() const override { return BPLayers::NUM; }
    BroadPhaseLayer GetBroadPhaseLayer(ObjectLayer l) const override { return l == Layers::NON_MOVING ? BPLayers::NON_MOVING : BPLayers::MOVING; }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(BroadPhaseLayer l) const override { return l == BPLayers::NON_MOVING ? "NON_MOVING" : "MOVING"; }
#endif
};
class ObjectVsBPFilter final : public ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(ObjectLayer o, BroadPhaseLayer b) const override { return o == Layers::MOVING || b == BPLayers::MOVING; }
};
class ObjectPairFilter final : public ObjectLayerPairFilter {
public:
    bool ShouldCollide(ObjectLayer a, ObjectLayer b) const override { return a == Layers::MOVING || b == Layers::MOVING; }
};

Vec3 J(const glm::vec3& v) { return Vec3(v.x, v.y, v.z); }
glm::vec3 G(Vec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
Quat J(const glm::quat& q) { return Quat(q.x, q.y, q.z, q.w); }
glm::quat G(QuatArg q) { return glm::quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ()); }

void traceImpl(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    LOG_INFO("jolt: %s", buf);
}
#ifdef JPH_ENABLE_ASSERTS
bool assertImpl(const char* expr, const char* msg, const char* file, uint line) {
    LOG_ERROR("jolt assert %s:%u: %s %s", file, line, expr, msg ? msg : "");
    return false;   // do not break into the debugger
}
#endif

// A box shape for an AABB; very thin boxes (glass, 12 mm) get at least 1 cm and a convex
// radius that fits inside them.
RefConst<Shape> boxShape(glm::vec3 half) {
    half = glm::max(half, glm::vec3(0.005f));
    float r = std::min(0.02f, 0.5f * std::min({half.x, half.y, half.z}));
    return BoxShapeSettings(J(half), r).Create().Get();
}
} // namespace

struct PhysicsWorld::Impl {
    bool ready = false;
    std::unique_ptr<TempAllocatorImpl> temp;
    std::unique_ptr<JobSystemThreadPool> jobs;
    BPLayerInterface bpLayers;
    ObjectVsBPFilter objVsBp;
    ObjectPairFilter objPair;
    std::unique_ptr<PhysicsSystem> system;
    std::vector<BodyID> statics;
    struct Kin { int item; BodyID body; glm::vec3 localCenter; glm::mat4 last{0.0f}; };
    std::vector<Kin> kinematic;
    Ref<CharacterVirtual> character;
    bool characterEnabled = true;
    Body* car = nullptr;
    Ref<VehicleConstraint> vehicle;
    Ref<VehicleCollisionTester> tester;
    float accumulator = 0.0f;
    int restFrames = 0;
};

PhysicsWorld::PhysicsWorld() : m(std::make_unique<Impl>()) {}
PhysicsWorld::~PhysicsWorld() { shutdown(); }
bool PhysicsWorld::ready() const { return m && m->ready; }

bool PhysicsWorld::init() {
    RegisterDefaultAllocator();
    Trace = traceImpl;
    JPH_IF_ENABLE_ASSERTS(AssertFailed = assertImpl;)
    if (!VerifyJoltVersionID()) {
        LOG_ERROR("jolt: header / library configuration mismatch (defines) - physics disabled");
        return false;
    }
    Factory::sInstance = new Factory();
    RegisterTypes();
    m->temp = std::make_unique<TempAllocatorImpl>(16 * 1024 * 1024);
    int threads = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) - 2, 1, 4);
    m->jobs = std::make_unique<JobSystemThreadPool>(cMaxPhysicsJobs, cMaxPhysicsBarriers, threads);
    m->system = std::make_unique<PhysicsSystem>();
    m->system->Init(8192, 0, 8192, 4096, m->bpLayers, m->objVsBp, m->objPair);
    m->system->SetGravity(Vec3(0, -9.81f, 0));
    m->ready = true;
    LOG_INFO("jolt physics %d.%d.%d ready (%d worker threads)", JPH_VERSION_MAJOR, JPH_VERSION_MINOR, JPH_VERSION_PATCH, threads);
    return true;
}

void PhysicsWorld::shutdown() {
    if (!m || !m->ready) return;
    BodyInterface& bi = m->system->GetBodyInterface();
    if (m->vehicle) {
        m->system->RemoveStepListener(m->vehicle);
        m->system->RemoveConstraint(m->vehicle);
        m->vehicle = nullptr;
    }
    if (m->car) { bi.RemoveBody(m->car->GetID()); bi.DestroyBody(m->car->GetID()); m->car = nullptr; }
    for (auto& k : m->kinematic) { bi.RemoveBody(k.body); bi.DestroyBody(k.body); }
    for (BodyID id : m->statics) { bi.RemoveBody(id); bi.DestroyBody(id); }
    m->kinematic.clear();
    m->statics.clear();
    m->character = nullptr;
    m->tester = nullptr;
    m->system.reset();
    m->jobs.reset();
    m->temp.reset();
    UnregisterTypes();
    delete Factory::sInstance;
    Factory::sInstance = nullptr;
    m->ready = false;
}

void PhysicsWorld::buildStatic(const Scene& scene, const Animator& animator, const std::function<float(float, float)>& terrain) {
    if (!ready()) return;
    BodyInterface& bi = m->system->GetBodyInterface();
    std::vector<bool> owned(scene.colliders.size(), false);   // colliders of animated objects -> kinematic
    for (const Interactive& it : const_cast<Animator&>(animator).items())
        if (it.colliderIndex >= 0 && it.hasCollisionBox && it.colliderIndex < static_cast<int>(owned.size())) owned[it.colliderIndex] = true;

    // all boxes in one static compound (one body: cheap broad phase)
    StaticCompoundShapeSettings compound;
    int boxes = 0;
    auto addBox = [&](const AABB& b) {
        glm::vec3 half = (b.max - b.min) * 0.5f;
        if (half.x <= 0 || half.y <= 0 || half.z <= 0) return;
        compound.AddShape(J((b.min + b.max) * 0.5f), Quat::sIdentity(), boxShape(half));
        ++boxes;
    };
    for (size_t i = 0; i < scene.colliders.size(); ++i)
        if (!owned[i]) addBox(scene.colliders[i].box);
    for (const AABB& w : scene.walkSurfaces) addBox(w);
    auto result = compound.Create();
    if (result.HasError()) {
        LOG_ERROR("jolt: static compound failed: %s", result.GetError().c_str());
    } else {
        BodyCreationSettings s(result.Get(), RVec3::sZero(), Quat::sIdentity(), EMotionType::Static, Layers::NON_MOVING);
        s.mFriction = 0.8f;
        m->statics.push_back(bi.CreateAndAddBody(s, EActivation::DontActivate));
    }

    // terrain: fine field (0.5 m) around the property, coarse field (4 m) for the landscape
    // with a no-collision hole under the fine one
    auto field = [&](float x0, float z0, float step, uint32 n, float holeHalf) {
        std::vector<float> h(static_cast<size_t>(n) * n);
        for (uint32 iz = 0; iz < n; ++iz)
            for (uint32 ix = 0; ix < n; ++ix) {
                float x = x0 + ix * step, z = z0 + iz * step;
                bool hole = holeHalf > 0 && std::abs(x) < holeHalf && std::abs(z) < holeHalf;
                h[static_cast<size_t>(iz) * n + ix] = hole ? HeightFieldShapeConstants::cNoCollisionValue : terrain(x, z);
            }
        HeightFieldShapeSettings hs(h.data(), Vec3(x0, 0, z0), Vec3(step, 1, step), n);
        hs.mBitsPerSample = 8;
        auto r = hs.Create();
        if (r.HasError()) { LOG_ERROR("jolt: height field failed: %s", r.GetError().c_str()); return; }
        BodyCreationSettings s(r.Get(), RVec3::sZero(), Quat::sIdentity(), EMotionType::Static, Layers::NON_MOVING);
        s.mFriction = 0.9f;
        m->statics.push_back(bi.CreateAndAddBody(s, EActivation::DontActivate));
    };
    if (terrain) {
        field(-128.0f, -128.0f, 0.5f, 512, 0.0f);
        field(-1024.0f, -1024.0f, 4.0f, 512, 124.0f);
    }
    m->system->OptimizeBroadPhase();
    LOG_INFO("jolt: static world: %d boxes in a compound + 2 terrain height fields", boxes);
}

void PhysicsWorld::buildKinematic(Animator& animator) {
    if (!ready()) return;
    BodyInterface& bi = m->system->GetBodyInterface();
    for (size_t i = 0; i < animator.items().size(); ++i) {
        Interactive& it = animator.items()[i];
        if (!it.hasCollisionBox || !it.node) continue;
        glm::vec3 half = (it.localCollision.max - it.localCollision.min) * 0.5f;
        BodyCreationSettings s(boxShape(half), RVec3::sZero(), Quat::sIdentity(), EMotionType::Kinematic, Layers::MOVING);
        BodyID id = bi.CreateAndAddBody(s, EActivation::DontActivate);
        m->kinematic.push_back({static_cast<int>(i), id, (it.localCollision.min + it.localCollision.max) * 0.5f});
    }
    syncKinematic(animator, 0.0f);
    LOG_INFO("jolt: %zu kinematic bodies (doors, sliders, gates)", m->kinematic.size());
}

void PhysicsWorld::syncKinematic(Animator& animator, float dt) {
    if (!ready()) return;
    BodyInterface& bi = m->system->GetBodyInterface();
    for (Impl::Kin& k : m->kinematic) {
        Interactive& it = animator.items()[k.item];
        glm::mat4 parent = it.node->parent() ? it.node->parent()->world() : glm::mat4(1.0f);
        glm::mat4 w = parent * it.node->transform.matrix();
        if (w == k.last) continue;
        glm::vec3 c = glm::vec3(w * glm::vec4(k.localCenter, 1.0f));
        glm::quat q = glm::normalize(glm::quat_cast(glm::mat3(w)));
        if (dt <= 0.0f || k.last == glm::mat4(0.0f)) bi.SetPositionAndRotation(k.body, RVec3(J(c)), J(q), EActivation::DontActivate);
        else bi.MoveKinematic(k.body, RVec3(J(c)), J(q), dt);
        k.last = w;
    }
}

void PhysicsWorld::step(float dt) {
    if (!ready()) return;
    // fixed 60 Hz steps (stable suspension at any frame rate), at most 4 per frame
    m->accumulator = std::min(m->accumulator + dt, 4.0f / 60.0f);
    while (m->accumulator >= 1.0f / 60.0f) {
        m->system->Update(1.0f / 60.0f, 1, m->temp.get(), m->jobs.get());
        m->accumulator -= 1.0f / 60.0f;
    }
}

// ---------------------------------------------------------------------------- walker
void PhysicsWorld::placeCharacter(const glm::vec3& feet) {
    if (!ready()) return;
    if (!m->character) {
        Ref<CharacterVirtualSettings> s = new CharacterVirtualSettings();
        // capsule 1.8 m tall, 0.25 m radius, standing on its lowest point
        s->mShape = RotatedTranslatedShapeSettings(Vec3(0, 0.9f, 0), Quat::sIdentity(), new CapsuleShape(0.65f, 0.25f)).Create().Get();
        s->mMaxSlopeAngle = DegreesToRadians(50.0f);
        s->mSupportingVolume = Plane(Vec3::sAxisY(), -0.25f);   // contacts on the lower hemisphere support
        s->mMass = 80.0f;
        s->mMaxStrength = 250.0f;
        s->mCharacterPadding = 0.02f;
        s->mPenetrationRecoverySpeed = 1.0f;
        s->mPredictiveContactDistance = 0.1f;
        m->character = new CharacterVirtual(s, RVec3(J(feet)), Quat::sIdentity(), 0, m->system.get());
    }
    m->character->SetPosition(RVec3(J(feet + glm::vec3(0, 0.02f, 0))));
    m->character->SetLinearVelocity(Vec3::sZero());
    m->character->RefreshContacts(m->system->GetDefaultBroadPhaseLayerFilter(Layers::MOVING),
                                  m->system->GetDefaultLayerFilter(Layers::MOVING), {}, {}, *m->temp);
}

void PhysicsWorld::setCharacterEnabled(bool on) { m->characterEnabled = on; }

glm::vec3 PhysicsWorld::moveCharacter(const glm::vec3& v, float dt) {
    if (!ready() || !m->character) return glm::vec3(0.0f);
    CharacterVirtual& c = *m->character;
    if (dt <= 0.0f) return G(c.GetPosition());
    c.UpdateGroundVelocity();
    Vec3 ground = c.GetGroundVelocity();
    Vec3 up = Vec3::sAxisY();
    Vec3 current = c.GetLinearVelocity();
    Vec3 vertical = up * current.Dot(up);
    Vec3 nv;
    if (c.GetGroundState() == CharacterBase::EGroundState::OnGround && (vertical - ground).Dot(up) < 0.1f)
        nv = ground;                                                   // standing: move with the floor
    else
        nv = vertical;                                                 // airborne: keep falling
    nv += m->system->GetGravity() * dt;
    nv += Vec3(v.x, 0.0f, v.z);
    c.SetLinearVelocity(nv);
    CharacterVirtual::ExtendedUpdateSettings us;
    us.mWalkStairsStepUp = Vec3(0, 0.25f, 0);      // stair risers are 0.18-0.19 m; tables (0.35 m) are not steps
    us.mStickToFloorStepDown = Vec3(0, -0.4f, 0);
    c.ExtendedUpdate(dt, m->system->GetGravity(), us, m->system->GetDefaultBroadPhaseLayerFilter(Layers::MOVING),
                     m->system->GetDefaultLayerFilter(Layers::MOVING), {}, {}, *m->temp);
    return G(c.GetPosition());
}

// ---------------------------------------------------------------------------- car
bool PhysicsWorld::createVehicle(const VehicleParams& p, const glm::vec3& pos, float yawDeg) {
    if (!ready()) return false;
    BodyInterface& bi = m->system->GetBodyInterface();
    RefConst<Shape> box = new RotatedTranslatedShape(J(p.boxCenter), Quat::sIdentity(), boxShape(p.halfExtents));
    RefConst<Shape> shape = OffsetCenterOfMassShapeSettings(Vec3(0, p.comHeight - p.boxCenter.y, 0), box).Create().Get();
    Quat rot = Quat::sRotation(Vec3::sAxisY(), DegreesToRadians(yawDeg));
    BodyCreationSettings bs(shape, RVec3(J(pos)), rot, EMotionType::Dynamic, Layers::MOVING);
    bs.mOverrideMassProperties = EOverrideMassProperties::CalculateInertia;
    bs.mMassPropertiesOverride.mMass = p.mass;
    bs.mFriction = 0.4f;
    m->car = bi.CreateBody(bs);
    bi.AddBody(m->car->GetID(), EActivation::Activate);

    VehicleConstraintSettings vs;
    vs.mUp = Vec3::sAxisY();
    vs.mForward = Vec3::sAxisZ();       // the model's nose points along +Z
    vs.mMaxPitchRollAngle = DegreesToRadians(60.0f);
    const float suspTop = 0.22f;        // suspension attachment above the resting wheel centre
    for (int i = 0; i < 4; ++i) {
        WheelSettingsWV* w = new WheelSettingsWV;
        bool front = i < 2;
        w->mPosition = J(p.wheelPos[i] + glm::vec3(0, suspTop, 0));
        w->mRadius = p.wheelRadius;
        w->mWidth = p.wheelWidth;
        w->mSuspensionMinLength = 0.04f;
        w->mSuspensionMaxLength = 0.34f;
        w->mSuspensionPreloadLength = 0.0f;
        w->mSuspensionSpring.mFrequency = front ? 1.7f : 1.8f;   // Hz: a firm GT
        w->mSuspensionSpring.mDamping = 0.6f;
        w->mMaxSteerAngle = front ? DegreesToRadians(p.maxSteerDeg) : 0.0f;
        w->mMaxBrakeTorque = 4200.0f;
        w->mMaxHandBrakeTorque = front ? 0.0f : 5000.0f;
        vs.mWheels.push_back(w);
    }
    vs.mAntiRollBars.resize(2);
    vs.mAntiRollBars[0].mLeftWheel = 0; vs.mAntiRollBars[0].mRightWheel = 1; vs.mAntiRollBars[0].mStiffness = 9000.0f;
    vs.mAntiRollBars[1].mLeftWheel = 2; vs.mAntiRollBars[1].mRightWheel = 3; vs.mAntiRollBars[1].mStiffness = 7000.0f;

    WheeledVehicleControllerSettings* ctl = new WheeledVehicleControllerSettings;
    ctl->mEngine.mMaxTorque = p.maxTorque;
    ctl->mEngine.mMaxRPM = p.maxRPM;
    ctl->mEngine.mMinRPM = p.minRPM;
    ctl->mTransmission.mMode = ETransmissionMode::Auto;
    ctl->mTransmission.mShiftUpRPM = 5800.0f;
    ctl->mTransmission.mShiftDownRPM = 2200.0f;
    ctl->mDifferentials.resize(2);   // 4MATIC+: fully variable AWD, rear-biased
    ctl->mDifferentials[0].mLeftWheel = 0; ctl->mDifferentials[0].mRightWheel = 1; ctl->mDifferentials[0].mEngineTorqueRatio = 0.4f;
    ctl->mDifferentials[1].mLeftWheel = 2; ctl->mDifferentials[1].mRightWheel = 3; ctl->mDifferentials[1].mEngineTorqueRatio = 0.6f;
    ctl->mDifferentialLimitedSlipRatio = 1.4f;
    vs.mController = ctl;

    m->vehicle = new VehicleConstraint(*m->car, vs);
    m->tester = new VehicleCollisionTesterCastCylinder(Layers::MOVING, 0.05f);
    m->vehicle->SetVehicleCollisionTester(m->tester);
    m->system->AddConstraint(m->vehicle);
    m->system->AddStepListener(m->vehicle);
    LOG_INFO("jolt: vehicle %.0f kg, AWD, %.0f Nm, 4 wheels r=%.2f m", p.mass, p.maxTorque, p.wheelRadius);
    return true;
}

void PhysicsWorld::setVehicleInput(float forward, float right, float brake, float handBrake) {
    if (!m->vehicle) return;
    auto* ctl = static_cast<WheeledVehicleController*>(m->vehicle->GetController());
    ctl->SetDriverInput(forward, right, brake, handBrake);
    BodyInterface& bi = m->system->GetBodyInterface();
    bool parked = forward == 0.0f && right == 0.0f && brake >= 1.0f && handBrake >= 1.0f;
    if (parked) {
        // a parked car is put to sleep once at rest: tyre models creep at near-zero slip
        if (m->car->IsActive() && m->car->GetLinearVelocity().Length() < 0.15f && m->car->GetAngularVelocity().Length() < 0.1f) {
            ++m->restFrames;
            if (m->restFrames > 20) bi.DeactivateBody(m->car->GetID());
        } else m->restFrames = 0;
    } else {
        m->restFrames = 0;
        bi.ActivateBody(m->car->GetID());
    }
}

VehicleState PhysicsWorld::vehicleState() const {
    VehicleState s;
    if (!m->vehicle || !m->car) return s;
    s.position = G(Vec3(m->car->GetPosition()));
    s.rotation = G(m->car->GetRotation());
    Vec3 local = m->car->GetRotation().Conjugated() * m->car->GetLinearVelocity();
    s.speed = local.GetZ();
    auto* ctl = static_cast<const WheeledVehicleController*>(m->vehicle->GetController());
    s.rpm = ctl->GetEngine().GetCurrentRPM();
    s.gear = ctl->GetTransmission().GetCurrentGear();
    s.steer = m->vehicle->GetWheel(0)->GetSteerAngle();
    for (uint i = 0; i < 4; ++i) {
        // wheelRight = the wheel model's right axis. Each wheel of this car model is authored in
        // place (the left ones already mirrored), so all four use the car's right, model -X;
        // +X turns them 180 degrees and shows the back of the rim
        Mat44 t = m->vehicle->GetWheelLocalTransform(i, -Vec3::sAxisX(), Vec3::sAxisY());
        glm::mat4 g;
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r) g[c][r] = t(r, c);
        s.wheelLocal[i] = g;
    }
    return s;
}

void PhysicsWorld::resetVehicle(const glm::vec3& pos, float yawDeg) {
    if (!m->car) return;
    BodyInterface& bi = m->system->GetBodyInterface();
    bi.SetPositionAndRotation(m->car->GetID(), RVec3(J(pos)), Quat::sRotation(Vec3::sAxisY(), DegreesToRadians(yawDeg)), EActivation::Activate);
    bi.SetLinearAndAngularVelocity(m->car->GetID(), Vec3::sZero(), Vec3::sZero());
}

bool PhysicsWorld::vehicleUpsideDown() const {
    if (!m->car) return false;
    return (m->car->GetRotation() * Vec3::sAxisY()).GetY() < 0.3f;
}

} // namespace sv
