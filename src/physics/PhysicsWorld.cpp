// Jolt Physics integration. Structure follows Jolt's HelloWorld sample (layers, allocators,
// job system) and its VehicleConstraintTest / CharacterVirtualTest samples (vehicle
// set-up, driver input, character update with stair walking).
#include "physics/PhysicsWorld.h"

#include "anim/Animator.h"
#include "core/Log.h"

#include <glm/gtc/matrix_transform.hpp>

#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/TaperedCylinderShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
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
#include <mutex>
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
    BodyID road;                       // Phase 8: the mountain road's triangle mesh (paved)
    struct Kin { int item; BodyID body; glm::vec3 localCenter; glm::mat4 last{0.0f}; };
    std::vector<Kin> kinematic;
    Ref<CharacterVirtual> character;
    bool characterEnabled = true;
    Body* car = nullptr;
    float roadStart = 0.0f;
    Ref<VehicleConstraint> vehicle;
    Ref<VehicleCollisionTester> tester;
    float accumulator = 0.0f;
    int restFrames = 0;
    // render interpolation: the vehicle state after the last two fixed steps; vehicleState()
    // blends them by how far the frame time is into the next step, so the car (and the
    // chase camera that follows it) move smoothly at any frame rate instead of in 60 Hz jumps
    VehicleState prev, cur;
    bool haveState = false, interpolate = true;
    VehicleState sample() const;
    // Phase 6 gearbox: Jolt's transmission in manual mode, shifted here like the AMG MCT
    struct Gearbox { int gear = 0; float switchLeft = 0.0f, releaseLeft = 0.0f, latency = 0.0f; } gearbox;
    float inputForward = 0.0f, inputBrake = 0.0f, brakeRpm = 0.0f, traction = 1.0f;   // brakeRpm > 0: engine rpm to show after the step
    // Phase 10.1: pulling away (see shift())
    float launch = 0.0f;               // the push asked of 1st / reverse (m/s^2), eased in
    float stick[4]{}, stickSide[4]{};  // static grip of each tyre on its ground at low speed (0 = Jolt's slip curve alone)
    bool wasPulling = false;
    void shift(float dt);
    // Phase 8.4: arcade-leaning driving dynamics (see assist()) and body contacts
    float inputRight = 0.0f, inputHand = 0.0f, baseTorque = 900.0f;
    float drift = 0.0f, bodySlip = 0.0f, yawRate = 0.0f, prevSlip = 0.0f;
    bool slipRateInit = false;
    bool nitro = false, nitroActive = false;
    void assist(float dt);
    struct Contacts final : public ContactListener {
        Impl& w;
        explicit Contacts(Impl& impl) : w(impl) {}
        void OnContactAdded(const Body& a, const Body& b, const ContactManifold& mf, ContactSettings&) override { handle(a, b, mf, false); }
        void OnContactPersisted(const Body& a, const Body& b, const ContactManifold& mf, ContactSettings&) override { handle(a, b, mf, true); }
        void handle(const Body& a, const Body& b, const ContactManifold& mf, bool persisted);
    };
    std::unique_ptr<Contacts> contacts;
    std::mutex impactLock;
    std::vector<VehicleImpact> impacts;
};

namespace {
// Body pose + wheel frames blended between two physics steps (translation lerp, rotation slerp).
glm::mat4 blendRigid(const glm::mat4& a, const glm::mat4& b, float t) {
    glm::quat qa = glm::quat_cast(glm::mat3(a)), qb = glm::quat_cast(glm::mat3(b));
    glm::mat4 r = glm::mat4_cast(glm::slerp(qa, qb, t));
    r[3] = glm::vec4(glm::mix(glm::vec3(a[3]), glm::vec3(b[3]), t), 1.0f);
    return r;
}
struct OnlyBody final : public BodyFilter {
    BodyID id;
    explicit OnlyBody(BodyID b) : id(b) {}
    bool ShouldCollide(const BodyID& b) const override { return b == id; }
};
} // namespace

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
    m->system->SetContactListener(nullptr);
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
    m->road = BodyID();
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
        if (!owned[i] && scene.colliders[i].trunkRadius <= 0.0f) addBox(scene.colliders[i].box);
    for (const AABB& w : scene.walkSurfaces) addBox(w);
    auto result = compound.Create();
    if (result.HasError()) {
        LOG_ERROR("jolt: static compound failed: %s", result.GetError().c_str());
    } else {
        BodyCreationSettings s(result.Get(), RVec3::sZero(), Quat::sIdentity(), EMotionType::Static, Layers::NON_MOVING);
        s.mFriction = 0.8f;
        m->statics.push_back(bi.CreateAndAddBody(s, EActivation::DontActivate));
    }

    // A separate compound keeps tyres on rocks and roots off the paved
    // surface classification. Shape origins are local to avoid precision loss.
    StaticCompoundShapeSettings forest;
    int trunks = 0, hulls = 0;
    for (const Collider& col : scene.colliders) {
        const float r = col.trunkRadius;
        if (!col.enabled || r <= 0.0f) continue;
        TaperedCylinderShapeSettings trunk(col.box.size().y * 0.5f, r * 0.74f, r * 1.07f, 0.015f);
        auto shape = trunk.Create();
        if (shape.HasError()) { LOG_ERROR("jolt: trunk: %s", shape.GetError().c_str()); continue; }
        forest.AddShape(J(col.box.center()), Quat::sIdentity(), shape.Get());
        ++trunks;
    }
    for (const auto& points : scene.roadsideHulls) {
        if (points.size() < 4) continue;
        Array<Vec3> local;
        for (const auto& p : points) local.push_back(J(p - points.front()));
        ConvexHullShapeSettings hull(local, 0.01f);
        auto shape = hull.Create();
        if (shape.HasError()) { LOG_WARN("jolt: roadside hull: %s", shape.GetError().c_str()); continue; }
        forest.AddShape(J(points.front()), Quat::sIdentity(), shape.Get());
        ++hulls;
    }
    if (trunks + hulls > 0) {
        auto shape = forest.Create();
        if (shape.HasError()) LOG_ERROR("jolt: forest compound: %s", shape.GetError().c_str());
        else {
            BodyCreationSettings s(shape.Get(), RVec3::sZero(), Quat::sIdentity(), EMotionType::Static, Layers::NON_MOVING);
            s.mFriction = 0.75f;
            m->statics.push_back(bi.CreateAndAddBody(s, EActivation::DontActivate));
            LOG_INFO("jolt: %d tapered trunks, %d roadside hulls", trunks, hulls);
        }
    }

    auto triangles = [](const std::vector<glm::vec3>& soup) {
        TriangleList tris;
        tris.reserve(soup.size() / 3);
        for (size_t i = 0; i + 2 < soup.size(); i += 3)
            tris.push_back(Triangle(Float3(soup[i].x, soup[i].y, soup[i].z), Float3(soup[i + 1].x, soup[i + 1].y, soup[i + 1].z),
                                    Float3(soup[i + 2].x, soup[i + 2].y, soup[i + 2].z)));
        return tris;
    };
    // Phase 8.3: guardrails and retaining walls are their own body. They used to share
    // the road's tyre-on-asphalt friction (1.0), so a body panel scraping a guardrail gripped
    // it and the car was yanked round into the rail; painted steel and concrete on a car's
    // flank slide (~0.3), with a little restitution so a glancing hit deflects the car.
    if (!scene.barrierTriangles.empty()) {
        MeshShapeSettings ms(triangles(scene.barrierTriangles));
        auto r = ms.Create();
        if (r.HasError()) LOG_ERROR("jolt: roadside barrier mesh failed: %s", r.GetError().c_str());
        else {
            BodyCreationSettings s(r.Get(), RVec3::sZero(), Quat::sIdentity(), EMotionType::Static, Layers::NON_MOVING);
            s.mFriction = 0.3f;
            s.mRestitution = 0.12f;
            s.mEnhancedInternalEdgeRemoval = true;
            m->statics.push_back(bi.CreateAndAddBody(s, EActivation::DontActivate));
            LOG_INFO("jolt: roadside barriers: %zu triangles", scene.barrierTriangles.size() / 3);
        }
    }
    // Phase 8: the mountain road (asphalt, ditches, junction, plaza) as one triangle mesh
    if (!scene.collisionTriangles.empty()) {
        MeshShapeSettings ms(triangles(scene.collisionTriangles));
        auto r = ms.Create();
        if (r.HasError()) LOG_ERROR("jolt: road mesh failed: %s", r.GetError().c_str());
        else {
            BodyCreationSettings s(r.Get(), RVec3::sZero(), Quat::sIdentity(), EMotionType::Static, Layers::NON_MOVING);
            s.mFriction = 1.0f;
            s.mEnhancedInternalEdgeRemoval = true;
            m->roadStart = scene.siteBounds.min.z;
            m->road = bi.CreateAndAddBody(s, EActivation::DontActivate);
            m->statics.push_back(m->road);
            LOG_INFO("jolt: mountain road mesh: %zu triangles", scene.collisionTriangles.size() / 3);
        }
    }

    // terrain: fine field (0.5 m) around the property, coarse field (4 m) for the landscape
    // with a no-collision hole under the fine one. Phase 8: a third fine field over the
    // mountain road region (Scene::fineTerrain), with holes in the other two beneath it.
    const glm::vec4 ft = scene.fineTerrain;
    const float ftX1 = ft.x + (ft.w - 1.0f) * ft.z, ftZ1 = ft.y + (ft.w - 1.0f) * ft.z;
    auto inFine = [&](float x, float z) { return ft.w > 0.0f && x > ft.x + 1e-3f && x < ftX1 - 1e-3f && z > ft.y + 1e-3f && z < ftZ1 - 1e-3f; };
    auto field = [&](float x0, float z0, float step, uint32 n, const std::function<bool(float, float)>& hole) {
        std::vector<float> h(static_cast<size_t>(n) * n);
        for (uint32 iz = 0; iz < n; ++iz)
            for (uint32 ix = 0; ix < n; ++ix) {
                float x = x0 + ix * step, z = z0 + iz * step;
                h[static_cast<size_t>(iz) * n + ix] = hole && hole(x, z) ? HeightFieldShapeConstants::cNoCollisionValue : terrain(x, z);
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
        // the region field ends half a cell inside the others' holes: no gap at the seams
        field(-128.0f, -128.0f, 0.5f, 512, [&](float x, float z) { return inFine(x, z); });
        field(-1024.0f, -1024.0f, 4.0f, 512, [&](float x, float z) { return (std::abs(x) < 124.0f && std::abs(z) < 124.0f) || inFine(x, z); });
        if (ft.w > 0.0f) field(ft.x, ft.y, ft.z, static_cast<uint32>(ft.w), nullptr);
    }
    m->system->OptimizeBroadPhase();
    LOG_INFO("jolt: static world: %d boxes in a compound + %d terrain height fields", boxes, ft.w > 0.0f ? 3 : 2);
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

std::vector<int> PhysicsWorld::syncKinematic(Animator& animator, float dt) {
    std::vector<int> blocked;
    if (!ready()) return blocked;
    BodyInterface& bi = m->system->GetBodyInterface();
    for (Impl::Kin& k : m->kinematic) {
        Interactive& it = animator.items()[k.item];
        glm::mat4 parent = it.node->parent() ? it.node->parent()->world() : glm::mat4(1.0f);
        glm::mat4 w = parent * it.node->transform.matrix();
        if (w == k.last) continue;
        glm::vec3 c = glm::vec3(w * glm::vec4(k.localCenter, 1.0f));
        glm::quat q = glm::normalize(glm::quat_cast(glm::mat3(w)));
        bool first = dt <= 0.0f || k.last == glm::mat4(0.0f);
        // Obstruction: a moving leaf may not sweep into the car. A kinematic body has
        // infinite mass, so moving it there would shove the 2 t car aside or lift it. The
        // leaf is tested at its new pose against the car body (3 cm margin); if it would
        // touch, the body stays where it was and the item is reported, so the animation
        // stops or reverses like a real door's safety edge.
        if (!first && m->car) {
            CollideShapeSettings cs;
            cs.mMaxSeparationDistance = 0.03f;
            AnyHitCollisionCollector<CollideShapeCollector> hit;
            OnlyBody only(m->car->GetID());
            m->system->GetNarrowPhaseQuery().CollideShape(bi.GetShape(k.body), Vec3::sReplicate(1.0f), RMat44::sRotationTranslation(J(q), RVec3(J(c))),
                                                          cs, RVec3::sZero(), hit, {}, {}, only);
            if (hit.HadHit()) { blocked.push_back(k.item); continue; }
        }
        if (first) bi.SetPositionAndRotation(k.body, RVec3(J(c)), J(q), EActivation::DontActivate);
        else bi.MoveKinematic(k.body, RVec3(J(c)), J(q), dt);
        k.last = w;
    }
    return blocked;
}

void PhysicsWorld::step(float dt) {
    if (!ready()) return;
    // fixed 60 Hz steps (stable suspension at any frame rate), at most 4 per frame
    m->accumulator = std::min(m->accumulator + dt, 4.0f / 60.0f);
    while (m->accumulator >= 1.0f / 60.0f) {
        if (m->vehicle) { m->shift(1.0f / 60.0f); m->assist(1.0f / 60.0f); }
        if (m->car && !m->road.IsInvalid()) {
            // Sweep the chassis against thin rails and trunks on the mountain.
            // Keep the original discrete solver around the house and garage.
            auto quality = m->car->GetPosition().GetZ() < m->roadStart ? EMotionQuality::LinearCast : EMotionQuality::Discrete;
            if (m->car->GetMotionProperties()->GetMotionQuality() != quality)
                m->system->GetBodyInterface().SetMotionQuality(m->car->GetID(), quality);
        }
        m->system->Update(1.0f / 60.0f, 1, m->temp.get(), m->jobs.get());
        if (m->vehicle && m->brakeRpm > 0.0f)
            static_cast<WheeledVehicleController*>(m->vehicle->GetController())->GetEngine().SetCurrentRPM(m->brakeRpm);
        m->accumulator -= 1.0f / 60.0f;
        if (m->vehicle) {
            m->prev = m->haveState ? m->cur : m->sample();
            m->cur = m->sample();
            m->haveState = true;
        }
    }
}

// ---------------------------------------------------------------------------- car body contacts
// Phase 8.4: impacts and scrapes of the car body. Jolt calls the listener from its worker
// threads during the step: the events go into a locked list the game takes after the step.
void PhysicsWorld::Impl::Contacts::handle(const Body& a, const Body& b, const ContactManifold& mf, bool persisted) {
    const Body* carBody = w.car;
    if (!carBody || (&a != carBody && &b != carBody) || mf.mRelativeContactPointsOn1.empty()) return;
    const bool first = &a == carBody;
    const Body& other = first ? b : a;
    if (other.IsSensor()) return;
    Vec3 n = first ? mf.mWorldSpaceNormal : -mf.mWorldSpaceNormal;   // car -> obstacle
    RVec3 p = first ? mf.GetWorldSpaceContactPointOn1(0) : mf.GetWorldSpaceContactPointOn2(0);
    Vec3 rel = carBody->GetPointVelocityCOM(Vec3(p - carBody->GetCenterOfMassPosition())) -
               other.GetPointVelocityCOM(Vec3(p - other.GetCenterOfMassPosition()));
    float closing = rel.Dot(n);
    float slide = (rel - n * closing).Length();
    VehicleImpact e;
    e.point = G(Vec3(p));
    e.normal = G(n);
    if (!persisted && closing > 2.0f) {
        e.speed = closing;
    } else if (persisted && slide > 2.5f && std::abs(n.GetY()) < 0.75f) {   // grinding along a rail or a wall
        e.speed = slide;
        e.scrape = true;
    } else if (persisted && slide > 4.0f && n.GetY() < -0.75f) {           // the floor pan on the road (bottoming out)
        e.speed = slide;
        e.scrape = true;
    } else return;
    std::lock_guard<std::mutex> l(w.impactLock);
    if (w.impacts.size() < 64) w.impacts.push_back(e);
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
    // collision: the body (sills to waistline) plus the glasshouse up to the roof, so doors,
    // the garage ceiling and the obstruction test see the car's real height (1.42 m)
    StaticCompoundShapeSettings carShape;
    carShape.AddShape(J(p.boxCenter), Quat::sIdentity(), boxShape(p.halfExtents));
    carShape.AddShape(J(p.cabinCenter), Quat::sIdentity(), boxShape(p.cabinHalf));
    RefConst<Shape> box = carShape.Create().Get();
    RefConst<Shape> shape = OffsetCenterOfMassShapeSettings(Vec3(0, p.comHeight, 0) - box->GetCenterOfMass(), box).Create().Get();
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
    // Phase 6: the GT 63's drivetrain instead of Jolt's 5-speed defaults. M177 4.0 V8 biturbo:
    // 900 Nm from 2,500 to 4,500 rpm, falling to ~78 % at the 6,500 rpm power peak; AMG
    // Speedshift MCT 9-speed with quick (wet clutch) shifts; final drive 2.82.
    ctl->mEngine.mNormalizedTorque.Clear();
    for (auto [r, t] : {std::pair{0.0f, 0.55f}, {1000.0f / 7000.0f, 0.62f}, {2500.0f / 7000.0f, 1.0f}, {4500.0f / 7000.0f, 1.0f},
                        {6500.0f / 7000.0f, 0.78f}, {1.0f, 0.66f}})
        ctl->mEngine.mNormalizedTorque.AddPoint(r, t);
    ctl->mEngine.mInertia = 0.25f;                      // a free-revving engine: quick blips on downshifts
    ctl->mTransmission.mMode = ETransmissionMode::Manual;   // shifted by Impl::shift (MCT logic)
    ctl->mTransmission.mGearRatios = {5.35f, 3.24f, 2.25f, 1.64f, 1.21f, 1.00f, 0.87f, 0.72f, 0.60f};
    ctl->mTransmission.mReverseGearRatios = {-4.80f};
    ctl->mTransmission.mSwitchTime = 0.15f;
    ctl->mTransmission.mClutchReleaseTime = 0.12f;
    ctl->mTransmission.mSwitchLatency = 0.35f;
    ctl->mTransmission.mShiftUpRPM = 6200.0f;
    ctl->mTransmission.mShiftDownRPM = 2000.0f;
    ctl->mDifferentials.resize(2);   // 4MATIC+: fully variable AWD, rear-biased
    ctl->mDifferentials[0].mLeftWheel = 0; ctl->mDifferentials[0].mRightWheel = 1; ctl->mDifferentials[0].mEngineTorqueRatio = 0.4f;
    ctl->mDifferentials[1].mLeftWheel = 2; ctl->mDifferentials[1].mRightWheel = 3; ctl->mDifferentials[1].mEngineTorqueRatio = 0.6f;
    for (auto& d : ctl->mDifferentials) d.mDifferentialRatio = 2.82f;
    ctl->mDifferentialLimitedSlipRatio = 1.4f;
    vs.mController = ctl;
    m->baseTorque = p.maxTorque;

    m->vehicle = new VehicleConstraint(*m->car, vs);
    // Phase 8.4: the tyre's grip budget. Jolt's default gives every tyre its full lateral
    // friction whatever it does along the road, so a locked or spinning rear wheel still
    // held the car straight: the hand brake only slowed it down and power never stepped the
    // tail out. Here a tyre that slips along the road loses side grip (a friction circle),
    // the hand brake drops the rear's side grip further, and once the car is sliding the rear
    // stays a little looser, so throttle and counter-steer hold a drift.
    Impl* impl = m.get();
    static_cast<WheeledVehicleController*>(m->vehicle->GetController())->SetTireMaxImpulseCallback(
        [impl](uint wheel, float& outLong, float& outLat, float susp, float longF, float latF, float longSlip, float, float) {
            const bool rear = wheel >= 2;
            longF = std::max(longF, impl->stick[wheel]);      // Phase 10.1: static grip at low speed
            latF = std::max(latF, impl->stickSide[wheel]);
            float s = std::min(1.0f, std::abs(longSlip) / 0.35f);
            s = s * s * (3.0f - 2.0f * s);
            float lat = latF * (1.0f - (rear ? 0.5f : 0.3f) * s);
            if (rear) {
                lat *= 1.0f - 0.38f * impl->inputHand;
                lat *= 1.0f - 0.30f * impl->drift;
            } else {
                lat *= 1.08f;   // a sharp front end: the nose goes where it is pointed
            }
            outLong = longF * susp;
            outLat = lat * susp;
        });
    m->tester = new VehicleCollisionTesterCastCylinder(Layers::MOVING, 0.05f);
    m->vehicle->SetVehicleCollisionTester(m->tester);
    m->system->AddConstraint(m->vehicle);
    m->system->AddStepListener(m->vehicle);
    m->contacts = std::make_unique<Impl::Contacts>(*m);
    m->system->SetContactListener(m->contacts.get());
    LOG_INFO("jolt: vehicle %.0f kg, AWD, %.0f Nm, 4 wheels r=%.2f m", p.mass, p.maxTorque, p.wheelRadius);
    return true;
}

void PhysicsWorld::setVehicleInput(float forward, float right, float brake, float handBrake) {
    if (!m->vehicle) return;
    auto* ctl = static_cast<WheeledVehicleController*>(m->vehicle->GetController());
    ctl->SetDriverInput(forward, right, brake, handBrake);
    m->inputForward = forward;
    m->inputBrake = brake;
    m->inputRight = right;
    m->inputHand = handBrake;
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

void PhysicsWorld::setVehicleNitro(bool on) { m->nitro = on; }

std::vector<VehicleImpact> PhysicsWorld::takeVehicleImpacts() {
    std::vector<VehicleImpact> out;
    std::lock_guard<std::mutex> l(m->impactLock);
    out.swap(m->impacts);
    return out;
}

VehicleState PhysicsWorld::vehicleState() const {
    if (!m->vehicle || !m->car) return VehicleState{};
    if (!m->haveState) return m->sample();
    // a sleeping car: the exact pose. Blending two identical poses still rounds differently
    // as the blend factor moves (~1 um), which would invalidate the cached shadow maps
    if (!m->interpolate || !m->car->IsActive()) return m->cur;
    // blend factor: how far the frame is into the next fixed step
    float a = std::clamp(m->accumulator * 60.0f, 0.0f, 1.0f);
    VehicleState s = m->cur;
    glm::mat4 body = blendRigid(glm::translate(glm::mat4(1.0f), m->prev.position) * glm::mat4_cast(m->prev.rotation),
                                glm::translate(glm::mat4(1.0f), m->cur.position) * glm::mat4_cast(m->cur.rotation), a);
    s.position = glm::vec3(body[3]);
    s.rotation = glm::normalize(glm::quat_cast(glm::mat3(body)));
    for (int i = 0; i < 4; ++i) s.wheelLocal[i] = blendRigid(m->prev.wheelLocal[i], m->cur.wheelLocal[i], a);
    s.speed = glm::mix(m->prev.speed, m->cur.speed, a);
    s.velocity = glm::mix(m->prev.velocity, m->cur.velocity, a);   // in step with the pose: the body lean and the driver's head follow its changes
    s.steer = glm::mix(m->prev.steer, m->cur.steer, a);
    return s;
}

void PhysicsWorld::setInterpolation(bool on) { m->interpolate = on; }

float PhysicsWorld::sweepSphere(const glm::vec3& from, const glm::vec3& to, float radius) const {
    if (!ready()) return 1.0f;
    glm::vec3 d = to - from;
    if (glm::dot(d, d) < 1e-8f) return 1.0f;
    RefConst<Shape> sphere = new SphereShape(radius);
    RShapeCast cast(sphere, Vec3::sReplicate(1.0f), RMat44::sTranslation(RVec3(J(from))), J(d));
    ShapeCastSettings settings;
    settings.mBackFaceModeTriangles = EBackFaceMode::CollideWithBackFaces;   // terrain seen from below
    settings.mBackFaceModeConvex = EBackFaceMode::CollideWithBackFaces;
    ClosestHitCollisionCollector<CastShapeCollector> hit;
    IgnoreSingleBodyFilter notCar(m->car ? m->car->GetID() : BodyID());
    m->system->GetNarrowPhaseQuery().CastShape(cast, settings, RVec3::sZero(), hit, {}, {}, notCar);
    return hit.HadHit() ? std::clamp(hit.mHit.mFraction, 0.0f, 1.0f) : 1.0f;
}

// Automatic shifting for the 9-speed MCT. Jolt's own auto mode drops to neutral whenever
// the throttle is released below the downshift rpm, so a coasting or braking car idled at
// 900 rpm and re-engaged with a jump. Here the car stays in gear (engine braking, blips on
// downshifts), shifts on the rpm the road speed implies, kicks down under load, and the
// clutch slips progressively in 1st / reverse at low speed: a launch holds ~3,000 rpm
// instead of flaring to the limiter. Only when rolling to a stop without throttle does it
// decouple to idle.
void PhysicsWorld::Impl::shift(float dt) {
    auto* ctl = static_cast<WheeledVehicleController*>(vehicle->GetController());
    VehicleTransmission& tr = ctl->GetTransmission();
    const auto& ratios = tr.mGearRatios;
    const float finalDrive = 2.82f, r = vehicle->GetWheel(0)->GetSettings()->mRadius;
    float v = (car->GetRotation().Conjugated() * car->GetLinearVelocity()).GetZ();
    float wheelRpm = v / (2.0f * JPH_PI * r) * 60.0f;
    auto gearRpm = [&](int g) { return g > 0 ? wheelRpm * ratios[g - 1] * finalDrive : g < 0 ? -wheelRpm * 4.8f * finalDrive : 0.0f; };
    Gearbox& b = gearbox;
    int want = b.gear;
    if (inputForward < 0.0f && v < 1.0f) want = -1;                              // reverse selected (car about stopped)
    else if (inputForward > 0.0f && b.gear <= 0 && v > -1.0f) want = 1;          // drive from neutral / reverse
    else if (b.gear == 0 && v > 2.0f) {                                          // rolling in N: engage the gear that fits
        want = 1;
        while (want < static_cast<int>(ratios.size()) && gearRpm(want) > 3000.0f) ++want;
    }
    if (want == b.gear && b.gear > 0 && b.latency <= 0.0f) {
        float rpm = gearRpm(b.gear);
        // shift map: light throttle short-shifts at ~2,300 rpm, full throttle runs to 6,200;
        // kickdown when the pedal is pressed hard below ~3,000 rpm
        float t = std::clamp(inputForward, 0.0f, 1.0f);
        float up = 2300.0f + 3900.0f * t * t;
        float down = t > 0.6f ? 3000.0f : 1250.0f + 1750.0f * t;
        if (rpm > up && b.gear < static_cast<int>(ratios.size()) && gearRpm(b.gear + 1) > 1300.0f) want = b.gear + 1;
        else if (b.gear > 1 && rpm < down && gearRpm(b.gear - 1) < std::max(up, 4500.0f)) want = b.gear - 1;
    }
    if (want != b.gear) {
        b.switchLeft = b.gear != 0 ? 0.15f : 0.0f;
        b.releaseLeft = 0.12f;
        b.latency = 0.35f;
        b.gear = want;
    }
    float friction = 1.0f;
    if (b.switchLeft > 0.0f) { b.switchLeft = std::max(0.0f, b.switchLeft - dt); friction = 0.0f; }
    else if (b.releaseLeft > 0.0f) { b.releaseLeft = std::max(0.0f, b.releaseLeft - dt); friction = 1.0f - b.releaseLeft / 0.12f; }
    b.latency = std::max(0.0f, b.latency - dt);
    // Phase 10.1: static grip at low speed. Jolt's tyre has no grip at zero slip, and near a
    // standstill one step's engine torque takes the slip from zero to many times the road speed:
    // the four wheels spun up and bit again on alternate steps, which shook the whole car at 30 Hz.
    // A tyre that is not sliding holds; the slip curve takes over between 30 and 60 km/h.
    {
        const BodyInterface& bi = system->GetBodyInterfaceNoLock();
        const float low = std::clamp((16.5f - std::abs(v)) / 8.0f, 0.0f, 1.0f) * (1.0f - drift) * (1.0f - std::clamp(inputHand, 0.0f, 1.0f));
        const float lowSide = low * std::clamp((8.0f - std::abs(v)) / 5.0f, 0.0f, 1.0f);   // sideways: the cornering feel is left alone from ~30 km/h
        for (int i = 0; i < 4; ++i) {
            const Wheel* w = vehicle->GetWheel(i);
            const float mu = w->HasContact() ? 1.1f * std::sqrt(std::max(bi.GetFriction(w->GetContactBodyID()), 0.0f)) : 0.0f;
            stick[i] = mu * low;
            stickSide[i] = mu * lowSide;
        }
    }
    // Phase 10.1: launch control in 1st / reverse. The clutch used to open with road speed alone
    // and the engine spun all four wheels at 40 km/h under a standing car, with the traction
    // control chopping at them: the car shook on the spot and crawled off. Now a steady push is
    // asked for, eased in over ~0.3 s; the clutch slips just enough to pass that torque while
    // the engine holds ~3,000 rpm, and closes by itself when the road speed catches up (~28 km/h).
    const bool pulling = std::abs(b.gear) == 1 && inputForward != 0.0f && inputForward * static_cast<float>(b.gear) > 0.0f && inputHand <= 0.5f;
    float pedal = -1.0f;   // >= 0: the throttle the launch asks for
    if (pulling) {
        const float g = std::abs(inputForward);
        float ease = std::clamp((std::abs(v) - 5.0f) / 10.0f, 0.0f, 1.0f);   // ... and eases into the pull the car has from ~50 km/h on
        ease = ease * ease * (3.0f - 2.0f * ease);
        const float ask = (b.gear > 0 ? 6.8f - 2.6f * ease : 3.2f) * std::sqrt(g) * (nitroActive ? 1.2f : 1.0f) * (1.0f + 1.5f * drift);
        launch = std::min(ask, launch + (6.0f + 2.0f * launch) * 3.0f * dt);
        const float ratio = (b.gear > 0 ? ratios[0] : 4.8f) * finalDrive, mass = 1.0f / car->GetMotionProperties()->GetInverseMass();
        const float climb = (car->GetRotation() * Vec3::sAxisZ()).GetY() * 9.81f * static_cast<float>(b.gear);   // a hill takes its share on top
        const float push = std::clamp(launch + std::clamp(climb, -2.0f, 3.0f) * std::min(1.0f, launch / 2.0f), 0.0f, 14.0f);
        const float torque = mass * push * r / ratio;                                                         // at the clutch (Nm)
        const VehicleEngine& en = ctl->GetEngine();
        const float rpm = en.GetCurrentRPM(), rolling = std::max(gearRpm(b.gear), 0.0f);
        const float slipW = std::max((rpm - rolling) * JPH_PI / 30.0f, 1.0f);                                    // clutch slip (rad/s)
        friction = std::min(friction, std::max(torque / (tr.mClutchStrength * slipW), 0.02f));
        const float slipRpm = torque / tr.mClutchStrength * 30.0f / JPH_PI;                                   // what the closed clutch needs
        const float hold = std::max(1400.0f + 1600.0f * std::min(launch / 5.0f, 1.0f), rolling + slipRpm);
        pedal = std::clamp(torque / std::max(en.GetTorque(1.0f), 1.0f) + (hold - rpm) / 1500.0f, 0.0f, 1.0f);
    } else {
        launch = 0.0f;
        // into 2nd with the torque 1st ended on, not with all of it at once
        if (wasPulling && b.gear == 2 && drift < 0.3f && !nitroActive) traction = std::min(traction, 0.25f);
    }
    wasPulling = pulling;
    if (inputForward == 0.0f && std::abs(v) < 1.5f) friction = 0.0f;                                 // stopping: idle
    // braking: Jolt's brake briefly locks the wheel angular velocity inside the step, which a
    // coupled engine follows down to idle. Decouple while braking and report the rpm the road
    // speed implies in the current gear instead (what the tachometer and the audio use).
    brakeRpm = 0.0f;
    if (inputBrake > 0.0f && inputForward == 0.0f && std::abs(v) > 1.5f && b.gear != 0) {
        friction = 0.0f;
        brakeRpm = std::clamp(std::abs(gearRpm(b.gear)), 900.0f, 7000.0f);
    }
    // Phase 8.4: a hand-brake turn is done with the clutch in (the rear wheels lock instead of
    // being driven through the hand brake)
    if (inputHand > 0.5f) friction = 0.0f;
    tr.Set(b.gear, std::clamp(friction, 0.0f, 1.0f));
    // traction control: 900 Nm through 1st (15:1 overall) is ~2x what the tyres can take.
    // Cut the throttle while a driven wheel slips more than ~12 %, restore it gradually.
    // Phase 10.1: near a standstill a slip ratio means nothing (any turn of the wheel divided by
    // no speed), so below ~8 m/s the slip speed counts instead.
    float slip = 0.0f;
    for (int i = 0; i < 4; ++i)
        slip = std::max(slip, std::abs(static_cast<const WheelWV*>(vehicle->GetWheel(i))->mLongitudinalSlip) * std::min(1.0f, std::abs(v) / 8.0f));
    // Phase 8.4: in a drift (and on nitro) the wheels are allowed to spin up: that is what holds the slide
    float allowed = 0.12f + 0.38f * drift + (nitroActive ? 0.1f : 0.0f);
    if (pulling)   // the launch already meters the torque: only trim it, in proportion to the slip
        traction = slip > allowed ? std::max(0.5f, traction - std::min(5.0f, 10.0f * (slip - allowed)) * dt) : std::min(1.0f, traction + 3.0f * dt);
    else
        traction = slip > allowed ? std::max(0.2f, traction - 5.0f * dt) : std::min(1.0f, traction + 1.5f * dt);
    if (pedal >= 0.0f) ctl->SetForwardInput((inputForward > 0.0f ? 1.0f : -1.0f) * pedal * traction);
    else if (inputForward != 0.0f) ctl->SetForwardInput(inputForward * traction);
}

VehicleState PhysicsWorld::Impl::sample() const {
    VehicleState s;
    s.position = G(Vec3(car->GetPosition()));
    s.rotation = G(car->GetRotation());
    Vec3 local = car->GetRotation().Conjugated() * car->GetLinearVelocity();
    s.speed = local.GetZ();
    auto* ctl = static_cast<const WheeledVehicleController*>(vehicle->GetController());
    s.rpm = ctl->GetEngine().GetCurrentRPM();
    s.gear = ctl->GetTransmission().GetCurrentGear();
    s.steer = vehicle->GetWheel(0)->GetSteerAngle();
    for (uint i = 0; i < 4; ++i) {
        // wheelRight = the wheel model's right axis. Each wheel of this car model is authored in
        // place (the left ones already mirrored), so all four use the car's right, model -X;
        // +X turns them 180 degrees and shows the back of the rim
        Mat44 t = vehicle->GetWheelLocalTransform(i, -Vec3::sAxisX(), Vec3::sAxisY());
        glm::mat4 g;
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r) g[c][r] = t(r, c);
        s.wheelLocal[i] = g;
        const Wheel* w = vehicle->GetWheel(i);
        s.contact[i] = w->HasContact();
        s.suspension[i] = w->GetSuspensionLength();
        s.contactPoint[i] = G(Vec3(w->GetContactPosition()));
        s.slip[i] = static_cast<const WheelWV*>(w)->mLongitudinalSlip;
        s.lateralSlip[i] = static_cast<const WheelWV*>(w)->mLateralSlip;
        s.paved[i] = w->HasContact() && !statics.empty() && (w->GetContactBodyID() == statics[0] || w->GetContactBodyID() == road);   // statics[0]: the box compound
    }
    s.velocity = G(car->GetLinearVelocity());
    s.bodySlip = bodySlip;
    s.yawRate = yawRate;
    s.drift = drift;
    s.nitro = nitroActive;
    return s;
}

// Phase 8.4: driving dynamics on top of Jolt's vehicle, for a game car's feel rather than a
// simulator's (applied before each fixed step, as velocity changes and forces on the body):
//  - grip driving: the yaw rate is nudged towards what the steering asks for (a bicycle
//    model, capped at what ~1 g of grip allows), so the car turns in crisply;
//  - drifting (the body sliding > ~7 deg, entered with the hand brake or power): throttle
//    keeps the speed up through the slide, counter-steer brings the nose back, and past
//    ~26 deg the slide is caught before it becomes a spin;
//  - nitro: +40 % engine torque and a push along the nose (~0.5 g), only on the ground;
//  - downforce rising with speed, and in the air the body's tumbling is damped so the car
//    lands on its wheels after a crest.
void PhysicsWorld::Impl::assist(float dt) {
    auto* ctl = static_cast<WheeledVehicleController*>(vehicle->GetController());
    if (!car->IsActive()) {   // parked and asleep: forces would pile up until it wakes
        drift = 0.0f;
        nitroActive = false;
        ctl->GetEngine().mMaxTorque = baseTorque;
        return;
    }
    int grounded = 0;
    for (int i = 0; i < 4; ++i) grounded += vehicle->GetWheel(i)->HasContact() ? 1 : 0;
    const Quat rot = car->GetRotation();
    const Vec3 up = rot * Vec3::sAxisY(), nose = rot * Vec3::sAxisZ();
    const Vec3 v = car->GetLinearVelocity();
    Vec3 w = car->GetAngularVelocity();
    const Vec3 local = rot.Conjugated() * v;
    const float speed = std::sqrt(local.GetX() * local.GetX() + local.GetZ() * local.GetZ());
    const float mass = 1.0f / car->GetMotionProperties()->GetInverseMass();
    bodySlip = speed > 2.0f && local.GetZ() > -0.5f ? std::atan2(local.GetX(), std::max(local.GetZ(), 0.0f)) : 0.0f;
    yawRate = w.Dot(up);
    auto sstep = [](float a, float b, float x) { float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); };

    // drift state: entered by sliding past ~5-16 deg or with the hand brake; held while the
    // throttle is on and the car is still sliding (power-over / Scandinavian style)
    float target = 0.0f;
    if (grounded >= 3 && local.GetZ() > 0.5f && speed > 7.0f) {
        target = std::clamp((std::abs(bodySlip) - 0.08f) / 0.2f, 0.0f, 1.0f);
        if (inputHand > 0.0f) target = std::max(target, 0.85f);
        if (drift > 0.3f && inputForward > 0.3f && std::abs(bodySlip) > 0.06f) target = std::max(target, 0.75f);
    }
    drift += (target - drift) * (1.0f - std::exp(-dt * (target > drift ? 8.0f : 2.5f)));

    nitroActive = nitro && grounded >= 2 && inputForward > 0.0f && local.GetZ() > -1.0f;
    ctl->GetEngine().mMaxTorque = baseTorque * (nitroActive ? 1.4f : 1.0f);
    if (nitroActive) car->AddForce(nose * (mass * 4.8f));

    if (grounded == 0) {   // airborne: damp roll / pitch tumbling, keep the yaw
        Vec3 tumble = w - up * w.Dot(up);
        car->SetAngularVelocity(w - tumble * std::min(1.0f, dt * 1.5f));
        slipRateInit = false;
        return;
    }
    if (grounded < 2) { slipRateInit = false; return; }
    car->AddForce(-up * (0.9f * speed * speed));   // downforce: ~0.16 g at 220 km/h

    float alpha = 0.0f;   // yaw acceleration about the body's up axis (rad/s^2, + = left)
    // grip driving: steer response (fades out in a drift and with the hand brake)
    const float steer = 0.5f * (vehicle->GetWheel(0)->GetSteerAngle() + vehicle->GetWheel(1)->GetSteerAngle());
    const float vz = std::max(local.GetZ(), 0.0f);
    float rDes = vz * std::tan(steer) / 2.7f;
    const float rMax = 0.95f * 9.81f / std::max(vz, 3.0f);
    rDes = std::clamp(rDes, -rMax, rMax);
    alpha += 2.6f * (rDes - yawRate) * (1.0f - drift) * (1.0f - inputHand) * sstep(3.0f, 10.0f, vz);
    // hand-brake turn: the steering kicks the tail out
    alpha += -inputRight * 2.2f * inputHand * sstep(5.0f, 15.0f, speed);
    if (drift > 0.01f) {
        // drift angle hold: a PD controller on the slip angle. The angle it holds is ~24 deg
        // with the throttle down; steering into the turn opens it (to ~40), counter-steer
        // closes it, lifting off straightens the car. Loose while the hand brake swings the tail.
        const float sgn = bodySlip >= 0.0f ? 1.0f : -1.0f;
        const float into = inputRight * sgn;                   // + = steering into the turn, - = counter-steer
        const float thr = std::max(inputForward, 0.0f);
        const float hold = sgn * std::clamp(0.42f + 0.28f * into, 0.04f, 0.72f) * (0.35f + 0.65f * thr);
        const float dSlip = slipRateInit ? (bodySlip - prevSlip) / dt : 0.0f;
        float pd = 7.0f * (bodySlip - hold) + 1.6f * std::clamp(dSlip, -6.0f, 6.0f);
        pd = std::clamp(pd, -9.0f, 9.0f);
        alpha += pd * drift * (1.0f - 0.75f * inputHand);
        if (std::abs(yawRate) > 2.4f) alpha -= (yawRate > 0.0f ? 1.0f : -1.0f) * 3.0f * (std::abs(yawRate) - 2.4f);   // spin limiter
        // throttle keeps the slide going: a push along the direction of travel
        Vec3 flat = v - up * v.Dot(up);
        float fl = flat.Length();
        if (inputForward > 0.0f && fl > 1.0f) car->AddForce(flat * (mass * 3.4f * inputForward * drift / fl));
    }
    car->SetAngularVelocity(w + up * (alpha * dt));
    prevSlip = bodySlip;
    slipRateInit = true;
}

void PhysicsWorld::resetVehicle(const glm::vec3& pos, float yawDeg, float speed) {
    resetVehicle(pos, glm::angleAxis(glm::radians(yawDeg), glm::vec3(0, 1, 0)), speed);
}

void PhysicsWorld::resetVehicle(const glm::vec3& pos, const glm::quat& rotation, float speed) {
    if (!m->car) return;
    BodyInterface& bi = m->system->GetBodyInterface();
    bi.SetPositionAndRotation(m->car->GetID(), RVec3(J(pos)), Quat(rotation.x, rotation.y, rotation.z, rotation.w).Normalized(), EActivation::Activate);
    bi.SetLinearAndAngularVelocity(m->car->GetID(), J(rotation * glm::vec3(0, 0, 1)) * speed, Vec3::sZero());
    m->cur = m->prev = m->sample();   // teleport: no blending from the old pose
    m->gearbox = Impl::Gearbox{};
    if (speed > 2.0f) {   // set down rolling: the wheels already turn and the gear fits the speed
        auto* ctl = static_cast<WheeledVehicleController*>(m->vehicle->GetController());
        const auto& ratios = ctl->GetTransmission().mGearRatios;
        for (Wheel* w : m->vehicle->GetWheels()) w->SetAngularVelocity(speed / w->GetSettings()->mRadius);
        const float axleRpm = speed / m->vehicle->GetWheel(0)->GetSettings()->mRadius * 60.0f / (2.0f * JPH_PI) * 2.82f;
        int gear = 1;
        while (gear < static_cast<int>(ratios.size()) && axleRpm * ratios[gear - 1] > 3000.0f) ++gear;
        m->gearbox.gear = gear;
        ctl->GetTransmission().Set(gear, 1.0f);
        ctl->GetEngine().SetCurrentRPM(axleRpm * ratios[gear - 1]);
    } else {   // set down at rest: wheels still turning from before would pull it away
        auto* ctl = static_cast<WheeledVehicleController*>(m->vehicle->GetController());
        for (Wheel* w : m->vehicle->GetWheels()) w->SetAngularVelocity(0.0f);
        ctl->GetTransmission().Set(0, 0.0f);
        ctl->GetEngine().SetCurrentRPM(ctl->GetEngine().mMinRPM);
    }
    m->traction = 1.0f;
    m->launch = 0.0f;
    m->wasPulling = false;
    m->drift = m->bodySlip = m->yawRate = m->prevSlip = 0.0f;
    m->slipRateInit = false;
    m->nitroActive = false;
    m->haveState = true;
}

bool PhysicsWorld::vehicleUpsideDown() const {
    if (!m->car) return false;
    return (m->car->GetRotation() * Vec3::sAxisY()).GetY() < 0.3f;
}

} // namespace sv
