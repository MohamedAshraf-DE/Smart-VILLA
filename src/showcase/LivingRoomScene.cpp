#include "showcase/LivingRoomScene.h"

#include "assets/ModelLoader.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "core/Timer.h"
#include "render/Primitives.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <map>

namespace sv {

const char* timeOfDayName(TimeOfDay t) {
    switch (t) {
        case TimeOfDay::Day: return "Day";
        case TimeOfDay::Evening: return "Blue hour";
        case TimeOfDay::Night: return "Night";
        default: return "";
    }
}

namespace {

// ------------------------------------------------------------------------------------
// Room dimensions (metres). Interior: X [-4.5, 4.5], Z [-3.5, 3.5], Y [0, 3.2].
// South (+Z) is fully glazed and faces the terrace and garden.
// ------------------------------------------------------------------------------------
constexpr float RX = 4.5f, RZ = 3.5f, H = 3.2f, T = 0.25f;   // half extents, ceiling height, wall thickness

using glm::vec2;
using glm::vec3;

// Collects boxes per material so each material becomes ONE mesh / draw call.
struct ArchBuilder {
    Scene& scene;
    std::map<const Material*, std::pair<MaterialPtr, MeshBuilder>> parts;
    size_t* triangleCounter;

    MeshBuilder& of(const MaterialPtr& m) {
        auto& p = parts[m.get()];
        p.first = m;
        return p.second;
    }
    void box(const MaterialPtr& m, vec3 a, vec3 b, bool collide = false, unsigned faces = MeshBuilder::All) {
        of(m).addBox(glm::min(a, b), glm::max(a, b), faces);
        if (collide) scene.colliders.push_back({"wall", AABB{glm::min(a, b), glm::max(a, b)}});
    }
    void flush(SceneNode* node) {
        for (auto& kv : parts) {
            if (kv.second.second.empty()) continue;
            *triangleCounter += kv.second.second.indices().size() / 3;
            node->addMesh(kv.second.second.build(), kv.second.first);
        }
        parts.clear();
    }
};

struct MatFactory {
    TextureCache& tc;
    TexturePtr t(const std::string& rel, TexUsage u) { return tc.request(paths::asset(rel), u); }

    // Poly Haven naming: textures/<id>/<id>_<map>_2k.jpg
    MaterialPtr polyHaven(const std::string& id, float tileMeters, bool ao = false) {
        auto m = std::make_shared<Material>();
        m->name = id;
        std::string p = "textures/" + id + "/" + id + "_";
        m->albedoMap = t(p + "diffuse_2k.jpg", TexUsage::Color);
        m->normalMap = t(p + "nor_gl_2k.jpg", TexUsage::Normal);
        m->roughnessMap = t(p + "rough_2k.jpg", TexUsage::Single);
        if (ao) m->occlusionMap = t(p + "ao_2k.jpg", TexUsage::Single);
        m->roughness = 1.0f;
        m->uvScale = vec2(1.0f / tileMeters);
        return m;
    }
    // ambientCG naming: textures/<id>/<id>_2K-JPG_<Map>.jpg
    MaterialPtr ambientCG(const std::string& id, float tileMeters, bool ao = false) {
        auto m = std::make_shared<Material>();
        m->name = id;
        std::string p = "textures/" + id + "/" + id + "_2K-JPG_";
        m->albedoMap = t(p + "Color.jpg", TexUsage::Color);
        m->normalMap = t(p + "NormalGL.jpg", TexUsage::Normal);
        m->roughnessMap = t(p + "Roughness.jpg", TexUsage::Single);
        if (ao) m->occlusionMap = t(p + "AmbientOcclusion.jpg", TexUsage::Single);
        m->roughness = 1.0f;
        m->uvScale = vec2(1.0f / tileMeters);
        return m;
    }
    MaterialPtr plain(const std::string& name, vec3 color, float roughness, float metallic = 0.0f) {
        auto m = std::make_shared<Material>();
        m->name = name;
        m->baseColor = glm::vec4(color, 1.0f);
        m->roughness = roughness;
        m->metallic = metallic;
        return m;
    }
};

glm::quat yawQuat(float deg) { return glm::angleAxis(glm::radians(deg), vec3(0, 1, 0)); }

} // namespace

bool LivingRoomScene::build(Scene& scene, Animator& animator, TextureCache& textures) {
    Timer timer;
    MatFactory mf{textures};
    ArchBuilder arch{scene, {}, &proceduralTriangles};

    // ---------------------------------------------------------------- materials ----
    MaterialPtr wood = mf.polyHaven("laminate_floor_02", 1.7f, true);
    wood->macroVariation = 0.35f;
    wood->baseColor = glm::vec4(1.0f, 0.97f, 0.93f, 1.0f);

    // Painted plaster: flat warm-white paint (albedo ~0.78). The plaster scan only supplies a
    // faint normal map - its colour map is too mottled for a contemporary painted interior.
    MaterialPtr plaster = mf.plain("painted plaster", vec3(0.80f, 0.785f, 0.75f), 0.88f);
    plaster->normalMap = mf.t("textures/plaster_grey_04/plaster_grey_04_nor_gl_2k.jpg", TexUsage::Normal);
    plaster->normalScale = 0.25f;
    plaster->uvScale = vec2(1.0f / 2.0f);

    MaterialPtr ceiling = mf.plain("ceiling paint", vec3(0.84f, 0.83f, 0.80f), 0.92f);
    ceiling->normalMap = plaster->normalMap;
    ceiling->normalScale = 0.12f;
    ceiling->uvScale = vec2(1.0f / 2.0f);

    MaterialPtr concrete = mf.polyHaven("concrete_slab_wall", 2.3f);
    concrete->baseColor = glm::vec4(1.05f, 1.03f, 1.0f, 1.0f);
    concrete->macroVariation = 0.25f;

    MaterialPtr marble = mf.ambientCG("Marble016", 2.2f);   // dark "Nero Marquina" style feature wall
    marble->roughness = 0.9f;
    MaterialPtr marbleWhite = mf.ambientCG("Marble012", 1.4f);

    MaterialPtr walnut = mf.polyHaven("walnut_veneer", 1.8f);
    walnut->baseColor = glm::vec4(0.9f, 0.85f, 0.8f, 1.0f);
    walnut->roughness = 0.85f;

    MaterialPtr rug = mf.ambientCG("Carpet014", 0.9f);
    rug->baseColor = glm::vec4(0.95f, 0.92f, 0.86f, 1.0f);
    rug->macroVariation = 0.2f;

    MaterialPtr travertine = mf.ambientCG("Travertine009", 1.6f);
    travertine->roughness = 1.2f;
    travertine->baseColor = glm::vec4(0.82f, 0.80f, 0.77f, 1.0f);   // sun-lit stone was clipping
    MaterialPtr grass = mf.polyHaven("leafy_grass", 2.2f, true);
    grass->macroVariation = 0.55f;
    grass->baseColor = glm::vec4(0.85f, 0.9f, 0.8f, 1.0f);

    MaterialPtr blackMetal = mf.plain("black anodised aluminium", vec3(0.035f), 0.32f, 1.0f);
    MaterialPtr steel = mf.plain("brushed steel", vec3(0.80f, 0.79f, 0.77f), 0.28f, 1.0f);
    MaterialPtr brass = mf.plain("brushed brass", vec3(0.91f, 0.75f, 0.45f), 0.3f, 1.0f);
    MaterialPtr felt = mf.plain("acoustic felt", vec3(0.018f), 0.95f);
    MaterialPtr grout = mf.plain("paver joint", vec3(0.06f, 0.055f, 0.05f), 1.0f);
    MaterialPtr firebox = mf.plain("firebox", vec3(0.015f), 0.7f);
    MaterialPtr burner = mf.plain("burner glass beads", vec3(0.05f, 0.045f, 0.04f), 0.25f);
    MaterialPtr painted = mf.plain("painted trim", vec3(0.78f, 0.76f, 0.72f), 0.45f);
    MaterialPtr tvBlack = mf.plain("tv glass", vec3(0.005f), 0.06f);

    auto glass = std::make_shared<Material>();
    glass->name = "architectural glass";
    glass->alphaMode = AlphaMode::Glass;
    glass->roughness = 0.03f;
    glass->transmission = 0.94f;
    glass->castShadow = false;

    groupInterior = scene.addGroup("Interior lights", false);
    groupFireplace = scene.addGroup("Fireplace", true);
    groupHallway = scene.addGroup("Hallway light", false);
    const vec3 warm = kelvinToRGB(3000.0f);

    auto ledStrip = std::make_shared<Material>();
    ledStrip->name = "LED strip";
    ledStrip->baseColor = glm::vec4(0.9f, 0.9f, 0.9f, 1.0f);
    ledStrip->emissive = warm;
    ledStrip->emissiveIntensity = 40.0f;
    ledStrip->lightGroup = groupInterior;
    ledStrip->castShadow = false;

    auto downlightLens = std::make_shared<Material>(*ledStrip);
    downlightLens->name = "downlight lens";
    downlightLens->emissiveIntensity = 60.0f;

    auto hallLens = std::make_shared<Material>(*downlightLens);
    hallLens->lightGroup = groupHallway;

    auto flame = std::make_shared<Material>();
    flame->name = "flame";
    flame->shading = ShadingModel::Flame;
    flame->alphaMode = AlphaMode::Additive;
    flame->emissive = vec3(1.0f);
    flame->emissiveIntensity = 14.0f;
    flame->lightGroup = groupFireplace;
    flame->castShadow = false;
    flame->doubleSided = true;

    // curtains: neutral linen; Foliage shading gives the sun-lit translucent glow
    auto linen = std::make_shared<Material>();
    linen->name = "linen curtain";
    linen->baseColor = glm::vec4(0.80f, 0.76f, 0.68f, 1.0f);
    linen->normalMap = mf.t("textures/Carpet014/Carpet014_2K-JPG_NormalGL.jpg", TexUsage::Normal);
    linen->normalScale = 0.6f;
    linen->uvScale = vec2(1.0f / 0.35f);
    linen->roughness = 0.9f;
    linen->doubleSided = true;
    linen->shading = ShadingModel::Foliage;

    // ---------------------------------------------------------------- architecture ----
    SceneNode* archNode = scene.root.addChild("architecture (procedural)");

    // foundation slab + interior floor
    arch.box(concrete, {-RX - T, -0.40f, -6.05f}, {RX + T, -0.15f, RZ + T});
    arch.box(wood, {-RX, -0.15f, -RZ}, {RX, 0.0f, RZ});
    arch.box(wood, {-4.5f, -0.15f, -5.8f}, {-2.3f, 0.0f, -RZ});   // hallway floor

    // ceiling (plaster underside) + concrete roof slab with a 1 m overhang over the terrace
    arch.box(ceiling, {-RX - T, H, -6.05f}, {RX + T, H + 0.05f, RZ + T + 1.0f});
    arch.box(concrete, {-RX - T, H + 0.05f, -6.05f}, {RX + T, H + 0.38f, RZ + T + 1.0f});

    // west wall: board-formed concrete with a ribbon window (z -2.6..1.6, y 0.9..2.3)
    const float wx0 = -RX - T, wx1 = -RX;
    arch.box(concrete, {wx0, 0, -RZ - T}, {wx1, 0.88f, RZ + T}, true);
    arch.box(concrete, {wx0, 2.3f, -RZ - T}, {wx1, H, RZ + T}, true);
    arch.box(concrete, {wx0, 0.88f, -RZ - T}, {wx1, 2.3f, -2.6f}, true);
    arch.box(concrete, {wx0, 0.88f, 1.6f}, {wx1, 2.3f, RZ + T}, true);
    arch.box(marbleWhite, {wx0 - 0.02f, 0.88f, -2.6f}, {wx1 + 0.06f, 0.92f, 1.6f});           // stone sill
    arch.box(blackMetal, {-4.66f, 2.25f, -2.6f}, {-4.58f, 2.3f, 1.6f});                        // window frame
    arch.box(blackMetal, {-4.66f, 0.92f, -2.6f}, {-4.58f, 0.97f, 1.6f});
    arch.box(blackMetal, {-4.66f, 0.92f, -2.6f}, {-4.58f, 2.3f, -2.55f});
    arch.box(blackMetal, {-4.66f, 0.92f, 1.55f}, {-4.58f, 2.3f, 1.6f});
    arch.box(blackMetal, {-4.66f, 0.97f, -0.525f}, {-4.58f, 2.25f, -0.475f});
    arch.box(glass, {-4.625f, 0.97f, -2.55f}, {-4.615f, 2.25f, 1.55f});

    // north wall: plaster, door opening x -3.9..-2.9 (2.6 m high) to the hallway
    const float nz0 = -RZ - T, nz1 = -RZ;
    arch.box(plaster, {-RX - T, 0, nz0}, {-3.9f, H, nz1}, true);
    arch.box(plaster, {-2.9f, 0, nz0}, {RX + T, H, nz1}, true);
    arch.box(plaster, {-3.9f, 2.6f, nz0}, {-2.9f, H, nz1}, true);
    arch.box(blackMetal, {-3.9f, 0, nz0}, {-3.88f, 2.6f, nz1});      // slim steel door frame
    arch.box(blackMetal, {-2.92f, 0, nz0}, {-2.9f, 2.6f, nz1});
    arch.box(blackMetal, {-3.9f, 2.58f, nz0}, {-2.9f, 2.6f, nz1});

    // east wall: plaster + walnut slat feature on acoustic felt
    arch.box(plaster, {RX, 0, -RZ - T}, {RX + T, H, RZ + T}, true);
    arch.box(felt, {RX - 0.03f, 0.0f, -2.9f}, {RX, H, 2.9f});
    for (float z = -2.9f; z < 2.85f; z += 0.1f) arch.box(walnut, {RX - 0.07f, 0.0f, z}, {RX - 0.03f, H, z + 0.05f});
    scene.colliders.push_back({"slat wall", AABB{{RX - 0.07f, 0, -2.9f}, {RX, H, 2.9f}}});

    // hallway behind the door (gives the door somewhere to lead)
    arch.box(plaster, {-RX - T, 0, -6.05f}, {-RX, H, nz0}, true);
    arch.box(plaster, {-2.3f, 0, -6.05f}, {-2.05f, H, nz0}, true);
    arch.box(plaster, {-RX - T, 0, -6.05f}, {-2.05f, H, -5.8f}, true);

    // marble chimney breast (x -1.2..2.6, 35 cm deep) with a linear fireplace
    const float cz0 = -RZ, cz1 = -3.15f, fx0 = -0.2f, fx1 = 1.6f, fy0 = 0.45f, fy1 = 0.85f;
    arch.box(marble, {-1.2f, 0, cz0}, {2.6f, fy0, cz1});
    arch.box(marble, {-1.2f, fy1, cz0}, {2.6f, H, cz1});
    arch.box(marble, {-1.2f, fy0, cz0}, {fx0, fy1, cz1});
    arch.box(marble, {fx1, fy0, cz0}, {2.6f, fy1, cz1});
    scene.colliders.push_back({"chimney breast", AABB{{-1.2f, 0, cz0}, {2.6f, H, cz1}}});
    arch.box(firebox, {fx0, fy0, cz0}, {fx1, fy1, cz0 + 0.04f});
    arch.box(firebox, {fx0, fy0, cz0 + 0.04f}, {fx1, fy0 + 0.02f, cz1});
    arch.box(firebox, {fx0, fy1 - 0.02f, cz0 + 0.04f}, {fx1, fy1, cz1});
    arch.box(burner, {fx0 + 0.15f, fy0 + 0.02f, -3.38f}, {fx1 - 0.15f, fy0 + 0.05f, -3.26f});
    arch.of(flame).addQuad({fx0 + 0.2f, fy0 + 0.05f, -3.32f}, {fx1 - 0.2f, fy0 + 0.05f, -3.32f},
                           {fx1 - 0.2f, fy1 - 0.03f, -3.32f}, {fx0 + 0.2f, fy1 - 0.03f, -3.32f},
                           {0, 0}, {1, 0}, {1, 1}, {0, 1});
    arch.box(glass, {fx0, fy0, cz1 - 0.006f}, {fx1, fy1, cz1 - 0.001f});
    arch.box(brass, {-1.2f, fy0 - 0.012f, cz1}, {2.6f, fy0, cz1 + 0.012f});   // thin brass reveal line

    // wall-mounted TV on the marble above the fire (procedural slab, 65")
    arch.box(blackMetal, {-0.03f, 1.35f, cz1}, {1.43f, 2.18f, cz1 + 0.035f});
    arch.box(tvBlack, {-0.02f, 1.36f, cz1 + 0.035f}, {1.42f, 2.17f, cz1 + 0.037f});

    // skirting (flush painted base, 8 cm)
    arch.box(painted, {-RX, 0, -RZ}, {-1.2f, 0.08f, -RZ + 0.012f});
    arch.box(painted, {2.6f, 0, -RZ}, {RX, 0.08f, -RZ + 0.012f});
    arch.box(painted, {RX - 0.082f, 0, 2.9f}, {RX - 0.07f, 0.08f, RZ});
    arch.box(painted, {RX - 0.082f, 0, -RZ}, {RX - 0.07f, 0.08f, -2.9f});
    arch.box(painted, {-RX, 0, -RZ}, {-RX + 0.012f, 0.08f, RZ});

    // ceiling: recessed LED slot grazing the walnut slats + recessed downlights
    arch.box(felt, {RX - 0.45f, H - 0.06f, -2.9f}, {RX - 0.07f, H, 2.9f}, false, MeshBuilder::NegY | MeshBuilder::NegX);
    arch.box(ledStrip, {RX - 0.40f, H - 0.062f, -2.85f}, {RX - 0.36f, H - 0.06f, 2.85f});

    const vec2 downlights[] = {{-2.6f, -1.4f}, {-2.6f, 1.6f}, {0.7f, 1.6f}, {3.2f, 1.6f}, {3.2f, -1.6f}};
    const vec2 washers[] = {{-0.75f, -2.75f}, {0.7f, -2.75f}, {2.15f, -2.75f}};
    auto addDownlight = [&](vec2 p, const MaterialPtr& lens) {
        arch.of(blackMetal).addCylinder({p.x, H - 0.012f, p.y}, 0.055f, 0.012f, 24, false);
        arch.of(lens).addDiscDown({p.x, H - 0.006f, p.y}, 0.045f, 24);
    };
    for (vec2 p : downlights) {
        addDownlight(p, downlightLens);
        LocalLight l;
        l.name = "downlight";
        l.position = {p.x, H - 0.03f, p.y};
        l.color = warm;
        l.intensity = 1.6f;
        l.range = 7.0f;
        l.direction = {0, -1, 0};
        l.cosInner = std::cos(glm::radians(22.0f));
        l.cosOuter = std::cos(glm::radians(45.0f));
        l.group = groupInterior;
        scene.lights.push_back(l);
    }
    for (vec2 p : washers) {   // wall-washers: graze the marble so its veining reads at night
        addDownlight(p, downlightLens);
        LocalLight l;
        l.name = "marble washer";
        l.position = {p.x, H - 0.03f, p.y};
        l.color = warm;
        l.intensity = 2.0f;
        l.range = 6.0f;
        l.direction = glm::normalize(vec3(0, -1, -0.32f));
        l.cosInner = std::cos(glm::radians(16.0f));
        l.cosOuter = std::cos(glm::radians(36.0f));
        l.group = groupInterior;
        scene.lights.push_back(l);
    }
    for (float z : {-2.2f, -0.75f, 0.75f, 2.2f}) {   // LED slot -> grazing light on the slats
        LocalLight l;
        l.name = "slat grazer";
        l.position = {RX - 0.38f, H - 0.08f, z};
        l.color = warm;
        l.intensity = 0.9f;
        l.range = 4.5f;
        l.direction = glm::normalize(vec3(0.18f, -1, 0));
        l.cosInner = std::cos(glm::radians(30.0f));
        l.cosOuter = std::cos(glm::radians(60.0f));
        l.group = groupInterior;
        scene.lights.push_back(l);
    }
    addDownlight({-3.4f, -4.8f}, hallLens);
    {
        LocalLight l;
        l.name = "hallway";
        l.position = {-3.4f, H - 0.03f, -4.8f};
        l.color = warm;
        l.intensity = 1.6f;
        l.range = 6.0f;
        l.direction = {0, -1, 0};
        l.cosInner = std::cos(glm::radians(30.0f));
        l.cosOuter = std::cos(glm::radians(60.0f));
        l.group = groupHallway;
        scene.lights.push_back(l);
    }
    {
        LocalLight l;
        l.name = "fireplace";
        l.position = {0.7f, 0.72f, -2.95f};
        l.color = kelvinToRGB(1700.0f);
        l.intensity = 0.55f;
        l.range = 6.0f;
        l.group = groupFireplace;
        l.flicker = 0.18f;
        scene.lights.push_back(l);
    }

    // south glazing: fixed panes on the outer track, one sliding panel on the inner track
    const float gz0 = 3.62f, gz1 = 3.70f;
    for (float x : {-4.5f, -2.28f, -0.03f, 2.22f, 4.44f}) arch.box(blackMetal, {x, 0, gz0}, {x + 0.06f, H, gz1});
    arch.box(blackMetal, {-RX, H - 0.06f, 3.55f}, {RX, H, gz1});
    arch.box(blackMetal, {-RX, 0, 3.55f}, {RX, 0.03f, gz1});
    for (auto [x0, x1] : {std::pair{-4.44f, -2.28f}, std::pair{-2.22f, -0.03f}, std::pair{2.28f, 4.44f}}) {
        arch.box(glass, {x0, 0.03f, 3.655f}, {x1, H - 0.06f, 3.665f});
        scene.colliders.push_back({"glazing", AABB{{x0, 0, gz0}, {x1, H, gz1}}});
    }
    arch.flush(archNode);

    // sliding panel (translation animation)
    SceneNode* slider = scene.root.addChild("sliding glass door");
    slider->transform.position = {0.0f, 0.0f, 3.58f};
    {
        ArchBuilder sb{scene, {}, &proceduralTriangles};
        sb.box(blackMetal, {0.0f, 0.03f, -0.03f}, {0.06f, H - 0.06f, 0.03f});
        sb.box(blackMetal, {2.19f, 0.03f, -0.03f}, {2.25f, H - 0.06f, 0.03f});
        sb.box(blackMetal, {0.06f, H - 0.10f, -0.03f}, {2.19f, H - 0.06f, 0.03f});
        sb.box(blackMetal, {0.06f, 0.03f, -0.03f}, {2.19f, 0.07f, 0.03f});
        sb.box(steel, {0.09f, 0.95f, -0.045f}, {0.11f, 1.35f, -0.03f});   // pull handle
        sb.box(glass, {0.06f, 0.07f, -0.005f}, {2.19f, H - 0.10f, 0.005f});
        sb.flush(slider);
    }
    scene.colliders.push_back({"sliding door", AABB{{0.0f, 0, 3.55f}, {2.25f, H, 3.61f}}});
    Interactive slide;
    slide.name = "Sliding glass door";
    slide.key = "slider";
    slide.node = slider;
    slide.duration = 2.0f;
    slide.apply = [](SceneNode& n, float e) { n.transform.position.x = -2.15f * e; };   // TRANSLATION
    slide.pickBox = AABB{{-2.2f, 0, 3.3f}, {2.25f, H, 3.9f}};
    slide.colliderIndex = static_cast<int>(scene.colliders.size()) - 1;
    slide.colliderOpenThreshold = 0.5f;
    animator.add(slide);

    // hinged door (rotation about the hinge line = hierarchical transform)
    SceneNode* hinge = scene.root.addChild("door hinge");
    hinge->transform.position = {-3.88f, 0.0f, -3.555f};
    SceneNode* leaf = hinge->addChild("door leaf");
    {
        ArchBuilder db{scene, {}, &proceduralTriangles};
        db.box(walnut, {0.0f, 0.0f, -0.045f}, {0.96f, 2.575f, 0.0f});
        db.of(steel).addCylinder({0.86f, 1.0f, 0.0f}, 0.009f, 0.0f, 12, false);
        db.box(steel, {0.85f, 0.99f, 0.0f}, {0.87f, 1.01f, 0.06f});        // lever: rose + arm
        db.box(steel, {0.70f, 0.99f, 0.05f}, {0.87f, 1.01f, 0.065f});
        db.box(steel, {0.85f, 0.99f, -0.105f}, {0.87f, 1.01f, -0.045f});
        db.box(steel, {0.70f, 0.99f, -0.12f}, {0.87f, 1.01f, -0.105f});
        db.flush(leaf);
    }
    scene.colliders.push_back({"door", AABB{{-3.9f, 0, -3.62f}, {-2.9f, 2.6f, -3.5f}}});
    Interactive door;
    door.name = "Hallway door";
    door.key = "door";
    door.node = hinge;
    door.duration = 1.4f;
    door.apply = [](SceneNode& n, float e) { n.transform.rotation = yawQuat(-95.0f * e); };   // ROTATION
    door.pickBox = AABB{{-3.95f, 0, -3.9f}, {-2.85f, 2.6f, -3.3f}};
    door.colliderIndex = static_cast<int>(scene.colliders.size()) - 1;
    animator.add(door);

    // curtains (scaling animation): anchored at the room corners, gathered when "open"
    auto addCurtain = [&](const char* key, const char* name, float anchorX, float x0, float width) {
        SceneNode* n = scene.root.addChild(name);
        n->transform.position = {anchorX, 0.0f, 0.0f};
        MeshBuilder mb;
        mb.addPleatedCurtain(x0, width, 0.02f, H - 0.03f, 3.42f, 0.08f, 0.16f, 6);
        proceduralTriangles += mb.indices().size() / 3;
        n->addMesh(mb.build(), linen);
        Interactive c;
        c.name = name;
        c.key = key;
        c.node = n;
        c.t = c.target = 1.0f;   // start open
        c.duration = 2.2f;
        c.apply = [](SceneNode& node, float e) { node.transform.scale.x = glm::mix(1.0f, 0.2f, e); };   // SCALING
        c.pickBox = AABB{{std::min(anchorX, anchorX + x0), 0, 3.2f}, {std::max(anchorX + x0 + width, anchorX), H, 3.55f}};
        animator.add(c);
    };
    addCurtain("curtainL", "Left curtain", -4.44f, 0.0f, 4.2f);
    addCurtain("curtainR", "Right curtain", 4.44f, -4.2f, 4.2f);
    // curtain track
    {
        MeshBuilder mb;
        mb.addBox({-RX, H - 0.04f, 3.38f}, {RX, H - 0.005f, 3.46f});
        archNode->addMesh(mb.build(), blackMetal);
    }

    // ---------------------------------------------------------------- exterior ----
    SceneNode* ext = scene.root.addChild("exterior (procedural)");
    {
        ArchBuilder eb{scene, {}, &proceduralTriangles};
        // travertine pavers 0.9 x 0.9 m with 8 mm joints
        const float tile = 0.9f, gap = 0.008f;
        for (int ix = 0; ix < 15; ++ix)
            for (int iz = 0; iz < 5; ++iz) {
                float x = -6.3f + ix * tile, z = RZ + T + iz * tile;
                eb.box(travertine, {x + gap * 0.5f, -0.05f, z + gap * 0.5f}, {x + tile - gap * 0.5f, -0.01f, z + tile - gap * 0.5f}, false,
                       MeshBuilder::PosY | MeshBuilder::PosX | MeshBuilder::NegX | MeshBuilder::PosZ | MeshBuilder::NegZ);
            }
        eb.box(grout, {-6.3f, -0.06f, RZ + T}, {7.2f, -0.03f, RZ + T + 4.5f});
        // low board-formed planter wall at the edge of the terrace
        eb.box(concrete, {-6.3f, -0.06f, 8.25f}, {7.2f, 0.45f, 8.5f}, true);
        eb.box(concrete, {7.2f, -0.06f, 3.75f}, {7.45f, 0.45f, 8.5f}, true);
        // lawn
        eb.box(grass, {-220.0f, -0.12f, -220.0f}, {220.0f, -0.06f, 220.0f}, false, MeshBuilder::PosY);
        eb.flush(ext);
    }

    // ---------------------------------------------------------------- imported models ----
    std::map<std::string, std::unique_ptr<SceneNode>> cache;
    auto place = [&](const std::string& rel, vec3 pos, float yawDeg, float scale, bool collide,
                     const ModelLoadOptions& opt = {}) -> SceneNode* {
        auto it = cache.find(rel);
        if (it == cache.end()) {
            ModelStats st;
            auto model = loadModel(paths::asset(rel), textures, opt, &st);
            if (!model) return nullptr;
            importedTriangles += st.triangles;
            modelLoadSeconds += st.seconds;
            it = cache.emplace(rel, std::move(model)).first;
        }
        SceneNode* n = scene.root.addChild(rel.substr(rel.find_last_of('/') + 1));
        n->transform.position = pos;
        n->transform.rotation = yawQuat(yawDeg);
        n->transform.scale = vec3(scale);
        n->addChild(it->second->clone());
        if (collide) {
            n->updateWorld(glm::mat4(1.0f));
            AABB b = n->worldBounds();
            b.min += vec3(0.08f, 0, 0.08f);
            b.max -= vec3(0.08f, 0, 0.08f);
            scene.colliders.push_back({rel, b});
        }
        return n;
    };

    ModelLoadOptions sofaOpt;
    sofaOpt.materialOverride = [](Material& m) {
        if (m.name.find("fabric") != std::string::npos) {   // warm greige velvet
            m.baseColor = glm::vec4(0.40f, 0.355f, 0.30f, 1.0f);
            m.roughness = 0.88f;
            m.metallic = 0.0f;
        }
    };
    place("models/GlamVelvetSofa/GlamVelvetSofa.glb", {0.7f, 0.0f, 0.42f}, 180.0f, 1.0f, true, sofaOpt);
    place("models/coffee_table_round_01/coffee_table_round_01.gltf", {0.7f, 0.0f, -1.25f}, 0.0f, 0.82f, true);
    place("models/mid_century_lounge_chair/mid_century_lounge_chair.gltf", {-1.55f, 0.0f, -1.55f}, 65.0f, 1.0f, true);
    place("models/modern_arm_chair_01/modern_arm_chair_01.gltf", {2.95f, 0.0f, -1.3f}, -75.0f, 1.0f, true);
    place("models/modern_wooden_cabinet/modern_wooden_cabinet.gltf", {-4.23f, 0.0f, -0.5f}, 90.0f, 1.0f, true);
    place("models/ceramic_vase_01/ceramic_vase_01.gltf", {-4.22f, 0.68f, -1.35f}, 20.0f, 1.0f, false);
    place("models/potted_plant_02/potted_plant_02.gltf", {-3.85f, 0.0f, 2.75f}, 30.0f, 1.15f, true);
    place("models/potted_plant_02/potted_plant_02.gltf", {3.95f, 0.0f, -3.0f}, -80.0f, 1.0f, true);
    place("models/modern_coffee_table_01/modern_coffee_table_01.gltf", {3.95f, 0.0f, 0.8f}, 0.0f, 1.0f, true);
    SceneNode* pendant = place("models/modern_ceiling_lamp_01/modern_ceiling_lamp_01.gltf", {3.95f, H - 1.173f, 0.8f}, 0.0f, 1.0f, false);
    if (pendant) {
        // make the opal globe glow when the interior lights are on
        std::vector<SceneNode*> stack{pendant};
        while (!stack.empty()) {
            SceneNode* s = stack.back(); stack.pop_back();
            for (MeshDraw& d : s->draws())
                if (d.material->name.find("globe") != std::string::npos || d.material->name.find("glass") != std::string::npos) {
                    auto m = std::make_shared<Material>(*d.material);
                    m->alphaMode = AlphaMode::Opaque;
                    m->emissive = warm;
                    m->emissiveIntensity = 6.0f;
                    m->lightGroup = groupInterior;
                    m->castShadow = false;
                    d.material = m;
                }
            for (auto& c : s->children()) stack.push_back(c.get());
        }
        LocalLight l;
        l.name = "pendant";
        l.position = {3.95f, H - 1.173f + 0.45f, 0.8f};
        l.color = warm;
        l.intensity = 0.8f;
        l.range = 6.0f;
        l.group = groupInterior;
        scene.lights.push_back(l);
    }
    place("models/potted_plant_02/potted_plant_02.gltf", {5.6f, -0.01f, 4.6f}, 140.0f, 1.3f, true);
    place("models/jacaranda_tree_opt/jacaranda_tree_opt.glb", {-8.5f, -0.06f, 12.5f}, 40.0f, 0.55f, false);
    scene.colliders.push_back({"tree trunk", AABB{{-9.0f, 0, 12.0f}, {-8.0f, 3, 13.0f}}});

    // rug (procedural thin box so it has a visible edge)
    {
        MeshBuilder mb;
        mb.addBox({-1.3f, 0.0f, -2.55f}, {2.7f, 0.012f, 0.35f}, MeshBuilder::All & ~MeshBuilder::NegY);
        proceduralTriangles += mb.indices().size() / 3;
        archNode->addMesh(mb.build(), rug);
    }

    // ---------------------------------------------------------------- lighting setup ----
    {
        SkySetup sky;
        sky.name = "meadow";
        sky.hdriPath = paths::asset("hdri/meadow_2_4k.hdr");
        sky.alignSun = true;
        sky.sunTargetXZ = {0.62f, 0.78f};   // sun from the south-east, through the glazing
        scene.environment.skies = {sky};
    }
    scene.environment.fogDensity = 0.0012f;
    scene.sun.angularRadius = 0.0075f;                 // a little wider than the real sun (forward scattering)

    scene.probes.push_back({"living room", {0.4f, 1.45f, -0.3f}, AABB{{-RX, -0.02f, -RZ}, {RX, H, 3.62f}}});
    scene.probes.push_back({"hallway", {-3.4f, 1.45f, -4.7f}, AABB{{-RX, -0.02f, -5.8f}, {-2.3f, H, -RZ}}});
    scene.shadowBounds = AABB{{-13.5f, -0.4f, -6.2f}, {9.5f, 11.5f, 19.5f}};
    scene.siteBounds = AABB{{-30.0f, -0.5f, -20.0f}, {30.0f, 14.0f, 30.0f}};

    // ---------------------------------------------------------------- camera bookmarks ----
    scene.bookmarks = {
        {"Hero: living room", {3.85f, 1.45f, 2.75f}, -52.0f, -7.0f, 64.0f},
        {"Fireplace & marble", {0.7f, 1.25f, 1.9f}, 0.0f, -3.0f, 55.0f},
        {"Garden view", {-2.3f, 1.5f, -2.6f}, 145.0f, -4.0f, 66.0f},
        {"Slat wall corner", {-1.0f, 1.55f, 0.9f}, 95.0f, -8.0f, 60.0f},
        {"Terrace", {4.5f, 1.65f, 11.5f}, -20.0f, -4.0f, 58.0f},
        {"Hallway door", {-1.4f, 1.6f, 0.4f}, -30.0f, -2.0f, 60.0f},
    };

    textures.flush();
    LOG_INFO("living room built in %.2f s: %zu procedural triangles, %zu imported triangles, %zu colliders, %zu lights",
             timer.elapsed(), proceduralTriangles, importedTriangles, scene.colliders.size(), scene.lights.size());
    return true;
}

void LivingRoomScene::applyTimeOfDay(Scene& scene, TimeOfDay t) {
    switch (t) {
        case TimeOfDay::Day:
            scene.sun.enabled = true;
            scene.environment.skyIntensity = 1.0f;
            scene.environment.skyTint = vec3(1.0f);
            scene.setGroup(groupInterior, false);
            scene.setGroup(groupHallway, false);
            break;
        case TimeOfDay::Evening:
            scene.sun.enabled = false;
            scene.environment.skyIntensity = 0.035f;
            scene.environment.skyTint = vec3(0.55f, 0.68f, 1.15f);
            scene.setGroup(groupInterior, true);
            scene.setGroup(groupHallway, true);
            break;
        case TimeOfDay::Night:
            scene.sun.enabled = false;
            scene.environment.skyIntensity = 0.004f;
            scene.environment.skyTint = vec3(0.45f, 0.55f, 1.2f);
            scene.setGroup(groupInterior, true);
            scene.setGroup(groupHallway, true);
            break;
        default: break;
    }
    scene.setGroup(groupFireplace, true);
    scene.probesDirty = true;
}

} // namespace sv
