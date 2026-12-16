#include "showcase/VillaInternal.h"

#include "core/Log.h"
#include "core/Progress.h"
#include "core/Paths.h"
#include "core/Timer.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace sv {

const char* dayPhaseName(DayPhase p) {
    switch (p) {
        case DayPhase::Day: return "Afternoon";
        case DayPhase::Sunset: return "Sunset";
        case DayPhase::BlueHour: return "Blue hour";
        case DayPhase::Night: return "Night";
        case DayPhase::RainyDusk: return "Rainy dusk";
        default: return "";
    }
}

DayPhase dayPhaseFromName(const std::string& n) {
    return n == "sunset" ? DayPhase::Sunset : n == "bluehour" ? DayPhase::BlueHour : n == "night" ? DayPhase::Night
         : n == "rainydusk" ? DayPhase::RainyDusk : DayPhase::Day;
}

namespace villa {

// =====================================================================================
// Model placement and lights
// =====================================================================================
std::unique_ptr<SceneNode> Ctx::load(const std::string& rel, int lightGroup) {
    if (lightGroup < 0) lightGroup = room >= 0 ? room : v.groupInterior;   // lamps follow the room circuit
    std::string key = rel + "#" + std::to_string(lightGroup);
    auto it = modelCache.find(key);
    if (it == modelCache.end()) {
        ModelLoadOptions opt;
        // Authored GLBs name their materials SV_*: replace them with the shared library
        // material (one texture set for the whole villa, consistent colours / roughness).
        opt.materialOverride = [this, lightGroup](Material& m) {
            auto lib = library.find(m.name);
            if (lib != library.end()) {
                m = *lib->second;
                if (m.lightGroup >= 0 || m.emissiveIntensity > 1.0f) m.lightGroup = lightGroup;
                return;
            }
            std::string n = m.name;
            std::transform(n.begin(), n.end(), n.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            if (n.find("leaves") != std::string::npos || n.find("leaf") != std::string::npos) {
                bool clipped = n.find("clipped") != std::string::npos;
                bool grass = n.find("grass") != std::string::npos || n.find("molinia") != std::string::npos;
                // sway at the top (m), flutter (m), plant height (m), phase variation
                m.wind = clipped ? glm::vec4(0.0f, 0.004f, 1.5f, 1.0f)
                       : grass   ? glm::vec4(0.035f, 0.006f, 0.5f, 2.0f)
                                 : glm::vec4(0.07f, 0.012f, 5.0f, 1.0f);
                m.roughness = std::max(m.roughness, 0.55f);
                // Phase 5: some exports leave leaf cards Opaque (the birch: square cards) - the
                // leaf texture's alpha decides; textures without alpha are unaffected
                if (m.alphaMode == AlphaMode::Opaque && m.albedoMap) { m.alphaMode = AlphaMode::Mask; m.alphaCutoff = 0.5f; m.doubleSided = true; }
            }
        };
        // "file.glb#far": a meshoptimizer far-distance LOD of the same file
        std::string file = rel;
        if (file.size() > 4 && file.compare(file.size() - 4, 4, "#far") == 0) { file.resize(file.size() - 4); opt.farLod = 0.1f; }
        ModelStats st;
        auto model = loadModel(paths::asset(file), textures, opt, &st);
        if (opt.farLod > 0.0f) LOG_INFO("far LOD %s: %zu -> %zu triangles (meshoptimizer)", file.c_str(), st.sourceTriangles, st.triangles);
        if (!model) return nullptr;
        v.importedTriangles += st.triangles;
        v.modelLoadSeconds += st.seconds;
        it = modelCache.emplace(key, std::move(model)).first;
    }
    return it->second->clone();
}

SceneNode* Ctx::place(const std::string& rel, vec3 pos, float yawDeg, float scale, bool collide, int lightGroup,
                      const char* category) {
    loading::pump();
    auto model = load(rel, lightGroup);
    if (!model) return nullptr;
    std::string name = rel.substr(rel.find_last_of('/') + 1);
    SceneNode* n = scene.root.addChild(name);
    n->transform.position = pos;
    n->transform.rotation = arch::yawQuat(yawDeg);
    n->transform.scale = vec3(scale);
    n->addChild(std::move(model));
    n->updateWorld(glm::mat4(1.0f));
    AABB b = n->worldBounds();
    if (collide) {
        // Shrink the box 6 cm per side so the walker can brush past furniture, but never
        // past its centre: a thin object (the 4.8 cm wall TV) would otherwise get min > max,
        // which broke std::clamp in Camera::collides (Debug assertion).
        AABB c = b;
        vec3 inset = glm::min(vec3(0.06f, 0, 0.06f), (b.max - b.min) * 0.5f);
        c.min += vec3(inset.x, 0, inset.z);
        c.max -= vec3(inset.x, 0, inset.z);
        scene.colliders.push_back({name, c});
    }
    placements.push_back({rel, category, name, pos, yawDeg, scale, b});
    return n;
}

int Ctx::swapMaterial(SceneNode* n, const std::string& name, const MaterialPtr& with) {
    if (!n) return 0;
    int count = 0;
    for (MeshDraw& d : n->draws())
        if (d.material && d.material->name == name) { d.material = with; ++count; }
    for (auto& ch : n->children()) count += swapMaterial(ch.get(), name, with);
    return count;
}

SceneNode* Ctx::placeLod(const std::vector<std::string>& files, const std::vector<float>& bands, vec3 pos, float yawDeg,
                         float scale, const char* category) {
    SceneNode* n = scene.root.addChild(files[0].substr(files[0].find_last_of('/') + 1));
    n->transform.position = pos;
    n->transform.rotation = arch::yawQuat(yawDeg);
    n->transform.scale = vec3(scale);
    for (size_t i = 0; i < files.size(); ++i) {
        auto model = load(files[i], -1);
        if (!model) continue;
        SceneNode* lod = n->addChild("lod" + std::to_string(i));
        lod->lodMin = bands[i];
        lod->lodMax = bands[i + 1];
        lod->addChild(std::move(model));
    }
    n->updateWorld(glm::mat4(1.0f));
    placements.push_back({files[0], category, n->name(), pos, yawDeg, scale, n->worldBounds()});
    return n;
}

// Light colour as a camera white-balanced for lamplight would record it. kelvinToRGB gives
// the raw linear chromaticity (2900 K ~ (1, 0.45, 0.17)): rendered as-is every lamp-lit room
// turns saturated orange, which is what an uncorrected camera shows, not what the eye sees.
// Interior photographers set ~3200-3500 K; here every artificial source is expressed relative
// to a 3400 K white point (von Kries scaling per channel), renormalised to max = 1. A 2700 K
// lamp stays visibly warmer than a 4000 K one, the sky and sun are unaffected.
glm::vec3 lampColor(float kelvin) {
    glm::vec3 c = kelvinToRGB(kelvin) / kelvinToRGB(3400.0f);
    return c / std::max(c.r, std::max(c.g, c.b));
}

LocalLight& Ctx::spot(const char* name, vec3 pos, vec3 dir, float kelvin, float intensity, float innerDeg, float outerDeg,
                      float range, int group, bool shadow) {
    LocalLight l;
    l.name = name;
    l.position = pos;
    l.direction = glm::normalize(dir);
    l.color = lampColor(kelvin);
    l.intensity = intensity;
    l.cosInner = std::cos(glm::radians(innerDeg));
    l.cosOuter = std::cos(glm::radians(outerDeg));
    l.range = range;
    l.group = group;
    l.castShadow = shadow;
    l.contactShadow = shadow;
    scene.lights.push_back(l);
    return scene.lights.back();
}

LocalLight& Ctx::point(const char* name, vec3 pos, float kelvin, float intensity, float range, int group) {
    LocalLight l;
    l.name = name;
    l.position = pos;
    l.color = lampColor(kelvin);
    l.intensity = intensity;
    l.range = range;
    l.group = group;
    scene.lights.push_back(l);
    return scene.lights.back();
}

int Ctx::setRoom(const std::string& name) {
    int g = scene.findGroup(name);
    if (g < 0) {
        g = scene.addGroup(name, false);
        v.interiorGroups.push_back(g);
    }
    room = g;
    return g;
}
MaterialPtr Ctx::lens() {
    auto& slot = lensByGroup[room];
    if (!slot) { slot = std::make_shared<Material>(*m.downLens); slot->lightGroup = room; }
    return slot;
}
MaterialPtr Ctx::led() {
    auto& slot = ledByGroup[room];
    if (!slot) { slot = std::make_shared<Material>(*m.ledStrip); slot->lightGroup = room; }
    return slot;
}

void Ctx::downlight(Arch& a, vec3 p, const MaterialPtr& lens, float radius) {
    a.of(m.blackMetal).addCylinder({p.x, p.y - 0.012f, p.z}, radius + 0.012f, 0.012f, 24, false);
    a.of(lens).addDiscDown({p.x, p.y - 0.008f, p.z}, radius, 24);
}

// =====================================================================================
// Materials: one shared library for architecture and furniture
// =====================================================================================
void buildMaterials(Ctx& c) {
    auto& mf = c.mf;
    Mats& m = c.m;
    const vec3 warm = lampColor(2900.0f);
    TexturePtr plasterN = mf.t("textures/plaster_grey_04/plaster_grey_04_nor_gl_2k.jpg", TexUsage::Normal);

    // ---- exterior -----------------------------------------------------------------------
    m.render = mf.plain("white render", vec3(0.78f, 0.77f, 0.74f), 0.88f);   // albedo ~0.77: white, not clipping in sun
    m.render->normalMap = plasterN;
    m.render->normalScale = 0.35f;
    m.render->uvScale = vec2(1.0f / 2.5f);
    m.renderSoffit = std::make_shared<Material>(*m.render);
    m.renderSoffit->name = "soffit render";

    m.cedar = mf.polyHaven("japanese_cedar_planks", 1.4f);
    m.cedar->baseColor = glm::vec4(0.70f, 0.58f, 0.50f, 1.0f);     // the scan is very orange: aged warm brown
    m.cedar->macroVariation = 0.25f;
    m.cedar->roughness = 1.0f;

    m.limestone = mf.polyHaven("marble_01", 2.4f);   // (Poly Haven "marble_01" is a limestone block wall)
    m.limestone->baseColor = glm::vec4(0.92f, 0.90f, 0.86f, 1.0f);
    m.limestone->macroVariation = 0.15f;
    m.concrete = mf.polyHaven("concrete_slab_wall", 2.3f);
    m.slabEdge = m.render;

    m.glass = std::make_shared<Material>();
    m.glass->name = "architectural glass";
    m.glass->alphaMode = AlphaMode::Glass;
    m.glass->roughness = 0.02f;
    m.glass->transmission = 0.92f;
    m.glass->castShadow = false;

    m.frame = mf.plain("black anodised aluminium", vec3(0.03f), 0.38f, 1.0f);
    m.blackMetal = m.frame;
    m.steel = mf.plain("brushed steel", vec3(0.78f, 0.77f, 0.75f), 0.3f, 1.0f);
    m.brass = mf.plain("brushed brass", vec3(0.88f, 0.72f, 0.45f), 0.32f, 1.0f);
    m.bronze = mf.plain("dark bronze", vec3(0.30f, 0.22f, 0.16f), 0.42f, 1.0f);

    m.deck = mf.ambientCG("Travertine009", 1.6f);
    m.deck->name = "terrace travertine";
    m.deck->baseColor = glm::vec4(0.80f, 0.78f, 0.74f, 1.0f);
    // The Travertine009 roughness map is a polished scan (mean 0.04): as-is every terrace would
    // be a mirror. Honed outdoor paving is ~0.6, so the map is replaced by a constant.
    m.deck->roughnessMap = nullptr;
    m.deck->roughness = 0.62f;
    m.deck->macroVariation = 0.12f;
    m.deckGrout = mf.plain("paving joint", vec3(0.22f, 0.21f, 0.19f), 1.0f);
    m.coping = m.deck;

    m.driveway = mf.polyHaven("brushed_concrete", 3.0f);
    m.driveway->baseColor = glm::vec4(1.25f, 1.22f, 1.18f, 1.0f);
    m.driveway->macroVariation = 0.08f;       // Phase 6: 0.2 left large blotches on the open driveway
    m.gravel = mf.polyHaven("clean_pebbles", 1.0f);
    m.grass = mf.polyHaven("leafy_grass", 2.2f, true);
    m.grass->macroVariation = 0.55f;
    m.grass->baseColor = glm::vec4(0.56f, 0.86f, 0.44f, 1.0f);   // the scan reads dry / yellow: irrigated lawn (Phase 6: greener, matches the blades)
    m.soilBed = mf.plain("planting bed bark mulch", vec3(0.075f, 0.055f, 0.042f), 1.0f);
    m.soilBed->normalMap = mf.t("textures/clean_pebbles/clean_pebbles_nor_gl_2k.jpg", TexUsage::Normal);
    m.soilBed->uvScale = vec2(1.0f / 0.8f);

    m.poolTile = mf.polyHaven("long_white_tiles", 0.9f);
    m.poolTile->name = "pool mosaic";
    m.poolTile->baseColor = glm::vec4(0.50f, 0.78f, 0.82f, 1.0f);
    m.poolTile->roughness = 0.5f;
    m.poolTile->waterLevel = WATER;
    m.poolTile->caustics = 1.0f;
    m.poolTile->waterAbsorption = vec3(0.40f, 0.07f, 0.035f);   // clear chlorinated water (per metre)

    m.water = std::make_shared<Material>();
    m.water->name = "pool water";
    m.water->shading = ShadingModel::Water;
    m.water->castShadow = false;
    m.water->roughness = 0.02f;
    m.water->waterLevel = WATER;
    m.water->waterAbsorption = vec3(0.40f, 0.07f, 0.035f);
    m.water->waterScatter = vec3(0.015f, 0.085f, 0.10f);
    m.water->waterGlow = lampColor(6000.0f) * vec3(0.10f, 0.32f, 0.40f) * 0.9f;   // lit water volume at night
    m.water->waterGlowGroup = c.v.groupPool;

    // spill sheet over the vanishing edge: a thin, slightly rough transmissive film
    m.spill = std::make_shared<Material>();
    m.spill->name = "pool spill sheet";
    m.spill->alphaMode = AlphaMode::Glass;
    m.spill->baseColor = glm::vec4(0.72f, 0.86f, 0.88f, 1.0f);
    m.spill->roughness = 0.12f;
    m.spill->transmission = 0.75f;
    m.spill->castShadow = false;

    auto led = [&](const char* name, vec3 col, float intensity, int group) {
        auto l = std::make_shared<Material>();
        l->name = name;
        l->baseColor = glm::vec4(0.9f, 0.9f, 0.9f, 1.0f);
        l->emissive = col;
        l->emissiveIntensity = intensity;
        l->lightGroup = group;
        l->castShadow = false;
        return l;
    };
    m.ledStrip = led("LED strip", warm, 30.0f, c.v.groupInterior);
    m.cabinetLight = m.ledStrip;
    m.ledExterior = led("exterior LED", warm, 22.0f, c.v.groupExterior);
    m.ledPool = led("pool light", lampColor(6000.0f), 30.0f, c.v.groupPool);
    m.downLens = led("downlight lens", warm, 60.0f, c.v.groupInterior);
    m.downLensExt = led("exterior downlight lens", warm, 60.0f, c.v.groupExterior);

    // ---- interior -----------------------------------------------------------------------
    m.floorStone = mf.ambientCG("Travertine009", 1.8f);
    m.floorStone->name = "polished travertine";
    m.floorStone->baseColor = glm::vec4(0.90f, 0.88f, 0.84f, 1.0f);
    m.floorStone->roughnessMap = nullptr;     // polished, not a mirror (scan map mean is 0.04)
    m.floorStone->roughness = 0.36f;   // honed-polished: soft sheen, no mirror
    m.floorGrout = mf.plain("stone joint", vec3(0.55f, 0.52f, 0.47f), 0.9f);

    m.plaster = mf.plain("painted plaster", vec3(0.80f, 0.785f, 0.75f), 0.9f);
    m.plaster->normalMap = plasterN;
    m.plaster->normalScale = 0.2f;
    m.plaster->uvScale = vec2(1.0f / 2.0f);
    m.ceiling = mf.plain("ceiling paint", vec3(0.83f, 0.82f, 0.79f), 0.93f);
    m.ceiling->normalMap = plasterN;
    m.ceiling->normalScale = 0.1f;
    m.ceiling->uvScale = vec2(1.0f / 2.0f);

    m.oak = mf.polyHaven("oak_veneer_01", 1.3f);
    m.oak->baseColor = glm::vec4(0.92f, 0.84f, 0.76f, 1.0f);
    m.oak->roughness = 0.9f;
    m.oakSlat = m.oak;
    m.walnut = mf.polyHaven("walnut_veneer", 1.8f);
    m.walnut->baseColor = glm::vec4(0.88f, 0.82f, 0.78f, 1.0f);
    m.walnut->roughness = 0.85f;
    m.marbleWhite = mf.ambientCG("Marble012", 2.2f);
    m.marbleWhite->roughness = 5.0f;          // x map (mean 0.066) -> ~0.33 honed marble (Phase 6: 0.21 read as wet plastic)
    m.marbleDark = mf.ambientCG("Marble016", 2.2f);
    m.marbleDark->roughness = 0.8f;           // Marble016 map is already honed
    m.travertineBench = std::make_shared<Material>(*m.floorStone);
    m.travertineBench->name = "travertine bench";
    m.travertineBench->roughness = 0.5f;

    m.parquet = mf.polyHaven("herringbone_parquet", 2.2f);
    m.parquet->baseColor = glm::vec4(0.95f, 0.90f, 0.84f, 1.0f);
    m.parquet->roughness = 5.0f;              // x map (mean 0.10) -> ~0.5 oiled oak
    m.rug = mf.ambientCG("Carpet014", 0.9f);
    m.rug->baseColor = glm::vec4(0.80f, 0.76f, 0.69f, 1.0f);
    m.rug->macroVariation = 0.2f;
    m.rugBed = std::make_shared<Material>(*m.rug);
    m.rugBed->baseColor = glm::vec4(0.55f, 0.53f, 0.50f, 1.0f);
    m.felt = mf.plain("acoustic felt", vec3(0.02f), 0.95f);
    m.mirror = mf.plain("mirror", vec3(0.92f), 0.03f, 1.0f);
    m.ovenGlass = mf.plain("oven glass", vec3(0.008f), 0.06f);
    m.tvGlass = m.ovenGlass;
    m.fireBox = mf.plain("firebox", vec3(0.015f), 0.7f);
    m.flame = std::make_shared<Material>();
    m.flame->name = "flame";
    m.flame->shading = ShadingModel::Flame;
    m.flame->alphaMode = AlphaMode::Additive;
    m.flame->emissive = vec3(1.0f);
    m.flame->emissiveIntensity = 14.0f;
    m.flame->lightGroup = c.v.groupFireplace;
    m.flame->castShadow = false;
    m.flame->doubleSided = true;

    m.sheer = std::make_shared<Material>();
    m.sheer->name = "sheer linen curtain";
    m.sheer->baseColor = glm::vec4(0.86f, 0.84f, 0.79f, 1.0f);
    m.sheer->normalMap = mf.t("textures/rough_linen/rough_linen_nor_gl_2k.jpg", TexUsage::Normal);
    m.sheer->normalScale = 0.6f;
    m.sheer->uvScale = vec2(1.0f / 0.5f);
    m.sheer->roughness = 0.9f;
    m.sheer->doubleSided = true;
    m.sheer->shading = ShadingModel::Foliage;   // thin translucent fabric: sun glows through
    m.curtainHeavy = std::make_shared<Material>(*m.sheer);
    m.curtainHeavy->baseColor = glm::vec4(0.42f, 0.38f, 0.33f, 1.0f);
    m.curtainHeavy->shading = ShadingModel::Standard;
    m.curtainHeavy->sheenColor = vec3(0.35f, 0.32f, 0.28f);
    m.curtainHeavy->sheenRoughness = 0.5f;

    m.bathTile = mf.ambientCG("Marble012", 1.6f);
    m.bathTile->name = "bathroom marble";
    m.bathTile->roughness = 4.8f;             // x map -> ~0.32 honed (Phase 6, was 0.24)
    m.bathTile->baseColor = glm::vec4(1.22f, 1.19f, 1.13f, 1.0f);   // Phase 4: lighter, warmer Carrara (the bath read dark and cold)
    m.garageFloor = mf.polyHaven("brushed_concrete", 2.5f);
    m.garageFloor->name = "garage epoxy concrete";
    m.garageFloor->baseColor = glm::vec4(1.4f, 1.38f, 1.35f, 1.0f);
    m.garageFloor->roughness = 0.6f;

    // ---- furniture library (names used inside the authored GLBs) ---------------------------
    auto fabric = [&](const char* name, vec3 col, const char* normalTex, float tile, float sheen) {
        auto f = mf.plain(name, col, 0.95f);
        f->normalMap = mf.t(normalTex, TexUsage::Normal);
        f->normalScale = 0.7f;
        f->uvScale = vec2(1.0f / tile);
        if (sheen > 0) { f->sheenColor = col * 0.6f + vec3(0.12f); f->sheenRoughness = sheen; }
        return f;
    };
    const char* carpetN = "textures/Carpet014/Carpet014_2K-JPG_NormalGL.jpg";
    const char* linenN = "textures/rough_linen/rough_linen_nor_gl_2k.jpg";
    const char* velvetN = "textures/velour_velvet/velour_velvet_nor_gl_2k.jpg";
    auto& L = c.library;
    L["SV_boucle"] = fabric("SV_boucle", vec3(0.78f, 0.75f, 0.69f), carpetN, 0.22f, 0.7f);
    L["SV_linen"] = fabric("SV_linen", vec3(0.84f, 0.82f, 0.78f), linenN, 0.45f, 0.0f);
    L["SV_linen_grey"] = fabric("SV_linen_grey", vec3(0.40f, 0.39f, 0.37f), linenN, 0.45f, 0.0f);
    L["SV_velvet_taupe"] = fabric("SV_velvet_taupe", vec3(0.34f, 0.28f, 0.23f), velvetN, 0.6f, 0.35f);
    L["SV_velvet_olive"] = fabric("SV_velvet_olive", vec3(0.22f, 0.24f, 0.15f), velvetN, 0.6f, 0.35f);
    L["SV_cushion_outdoor"] = fabric("SV_cushion_outdoor", vec3(0.84f, 0.82f, 0.77f), linenN, 0.5f, 0.0f);
    L["SV_rope"] = fabric("SV_rope", vec3(0.58f, 0.52f, 0.44f), carpetN, 0.15f, 0.0f);
    auto leather = [&](const char* name, vec3 tint, float rough) {
        auto l = mf.polyHaven("leather_white", 0.6f);
        l->name = name;
        l->baseColor = glm::vec4(tint, 1.0f);
        l->roughness = rough;
        return l;
    };
    L["SV_leather_cognac"] = leather("SV_leather_cognac", vec3(0.55f, 0.30f, 0.15f), 0.9f);
    L["SV_leather_cream"] = leather("SV_leather_cream", vec3(0.88f, 0.83f, 0.74f), 0.9f);
    L["SV_oak"] = m.oak;
    L["SV_walnut"] = m.walnut;
    auto teak = std::make_shared<Material>(*m.oak);
    teak->name = "SV_teak";
    teak->baseColor = glm::vec4(0.72f, 0.56f, 0.42f, 1.0f);
    L["SV_teak"] = teak;
    auto trav = std::make_shared<Material>(*m.floorStone);
    trav->name = "SV_travertine";
    trav->roughness = 0.55f;
    trav->uvScale = vec2(1.0f / 0.9f);
    L["SV_travertine"] = trav;
    L["SV_marble_white"] = m.marbleWhite;
    L["SV_metal_black"] = m.blackMetal;
    L["SV_brass"] = m.brass;
    L["SV_steel"] = m.steel;
    L["SV_ceramic_white"] = mf.plain("SV_ceramic_white", vec3(0.90f, 0.90f, 0.88f), 0.12f);
    L["SV_planter_white"] = std::make_shared<Material>(*m.render);
    L["SV_planter_dark"] = mf.plain("SV_planter_dark", vec3(0.09f), 0.6f);
    L["SV_soil"] = m.soilBed;
    L["SV_concrete"] = m.driveway;
    L["SV_mirror"] = m.mirror;
    L["SV_hedge_core"] = mf.plain("SV_hedge_core", vec3(0.025f, 0.045f, 0.018f), 1.0f);
    auto glow = [&](const char* name, vec3 base, float rough, float emissive) {
        auto g = mf.plain(name, base, rough);
        g->emissive = warm;
        g->emissiveIntensity = emissive;
        g->lightGroup = c.v.groupInterior;
        g->castShadow = false;
        return g;
    };
    L["SV_glass_opal"] = glow("SV_glass_opal", vec3(0.93f, 0.92f, 0.88f), 0.35f, 8.0f);
    L["SV_lamp_shade"] = glow("SV_lamp_shade", vec3(0.90f, 0.86f, 0.78f), 0.9f, 2.5f);
    L["SV_emissive_warm"] = glow("SV_emissive_warm", vec3(0.95f), 0.5f, 30.0f);
    L["SV_lamp_shade"]->shading = ShadingModel::Foliage;   // translucent linen shade
}

} // namespace villa

// =====================================================================================
// Time of day
// =====================================================================================
// The four Poly Haven skies are each normalised for display, not calibrated against each
// other: metered with open exposure limits, the night and dusk HDRIs came out as bright as
// the afternoon one (garden view: day -1.7, sunset -0.6, blue hour -0.1, night -1.5 log2).
// skyIntensity / sunScale put them on one physical scale relative to the afternoon
// (sunset ~ -1.5 EV, blue hour ~ -4 EV, night ~ -7.5 EV); the artificial lights keep their
// absolute intensity, so they dominate after dark exactly as in reality.
// Exposure limits (log2 metered luminance): the camera may brighten a dim interior or a
// dusk scene only down to expMin, so night stays night; expBias darkens evening moods.
VillaScene::PhaseSettings VillaScene::settingsFor(DayPhase p) const {
    PhaseSettings s;
    switch (p) {
        case DayPhase::Day:
            s.sky = 0; s.skyIntensity = 1.0f; s.sunScale = 1.0f; s.fog = 0.0010f;
            s.expMin = -5.0f; s.expMax = 2.0f; s.expBias = 0.0f;
            s.grade = {glm::vec3(1.0f), 1.04f, 1.03f};
            break;
        case DayPhase::Sunset:
            s.sky = 1; s.skyIntensity = 0.22f; s.sunScale = 0.30f; s.fog = 0.0016f;
            s.expMin = -6.0f; s.expMax = 1.0f; s.expBias = -0.25f;
            s.grade = {glm::vec3(1.03f, 1.0f, 0.95f), 1.06f, 1.05f};
            s.interior = true; s.exterior = true; s.street = true;
            break;
        case DayPhase::BlueHour:
            s.sky = 2; s.skyIntensity = 0.025f; s.sunScale = 0.0f; s.fog = 0.0012f;
            s.expMin = -5.2f; s.expMax = 0.0f; s.expBias = -0.4f;
            s.grade = {glm::vec3(0.98f, 1.0f, 1.04f), 1.08f, 1.02f};
            s.interior = s.exterior = s.pool = s.roof = s.street = true;
            break;
        case DayPhase::Night:
            s.sky = 3; s.skyIntensity = 0.009f; s.sunScale = 0.0f; s.fog = 0.0008f;
            s.expMin = -6.2f; s.expMax = -1.0f; s.expBias = -0.5f;
            s.grade = {glm::vec3(1.0f, 1.0f, 1.02f), 1.1f, 0.98f};
            s.interior = s.exterior = s.pool = s.roof = s.street = true;
            break;
        case DayPhase::RainyDusk:   // Phase 10: between sunset and blue hour under closed cloud: even, cool light, no sun
            s.sky = 4; s.skyIntensity = 0.11f; s.sunScale = 0.0f; s.fog = 0.0013f;
            s.skyTint = glm::vec3(0.80f, 0.97f, 1.20f);
            s.expMin = -5.6f; s.expMax = 0.5f; s.expBias = -0.20f;
            s.grade = {glm::vec3(0.99f, 1.0f, 1.02f), 1.07f, 1.12f};
            s.interior = s.exterior = s.pool = s.street = true;
            break;
        default: break;
    }
    return s;
}

// Linear blend of two phase settings (the sky index of 'b' is kept; the sky cross-fade
// itself is done by the renderer through skyA / skyB / skyBlend).
static float smooth01(float t) { return t * t * (3.0f - 2.0f * t); }

void VillaScene::apply(Scene& scene, const PhaseSettings& a, const PhaseSettings& b, float t) {
    EnvironmentSettings& e = scene.environment;
    float k = smooth01(t);   // smoothstep: no visible start / stop of the fade
    e.skyA = a.sky;
    e.skyB = b.sky;
    e.skyBlend = k;
    auto lerp = [k](float x, float y) { return x + (y - x) * k; };
    // sky brightness fades evenly in stops (log space), not linearly
    e.skyIntensity = std::exp2(lerp(std::log2(std::max(a.skyIntensity, 1e-6f)), std::log2(std::max(b.skyIntensity, 1e-6f))));
    e.skyTint = glm::mix(a.skyTint, b.skyTint, k);
    e.fogDensity = lerp(a.fog, b.fog);
    e.emissiveScale = lerp(a.emissive, b.emissive);
    // exposure limits move in EV (log2) space, so the metered target changes evenly
    e.exposureMinLog2 = lerp(a.expMin, b.expMin);
    e.exposureMaxLog2 = lerp(a.expMax, b.expMax);
    e.exposureBias = lerp(a.expBias, b.expBias);
    e.grade.whiteBalance = glm::mix(a.grade.whiteBalance, b.grade.whiteBalance, k);
    e.grade.contrast = lerp(a.grade.contrast, b.grade.contrast);
    e.grade.saturation = lerp(a.grade.saturation, b.grade.saturation);
    e.skies[a.sky].sunScale = a.sunScale;
    e.skies[b.sky].sunScale = b.sunScale;
    scene.sun.enabled = a.sunScale > 0.0f || b.sunScale > 0.0f;
}

void VillaScene::setPhase(Scene& scene, DayPhase p, float seconds) {
    if (m_t < 1.0f) {
        // interrupted fade: continue from the state currently on screen. The sky being
        // faded out is dropped, so snap to whichever of the two skies dominates.
        float k = smooth01(m_t);
        PhaseSettings now = k < 0.5f ? m_from : m_to;
        auto lerp = [k](float x, float y) { return x + (y - x) * k; };
        now.skyIntensity = std::exp2(lerp(std::log2(std::max(m_from.skyIntensity, 1e-6f)), std::log2(std::max(m_to.skyIntensity, 1e-6f))));
        now.expMin = lerp(m_from.expMin, m_to.expMin);
        now.expMax = lerp(m_from.expMax, m_to.expMax);
        now.expBias = lerp(m_from.expBias, m_to.expBias);
        now.fog = lerp(m_from.fog, m_to.fog);
        m_from = now;
    } else {
        m_from = m_to;
    }
    m_target = p;
    m_to = settingsFor(p);
    m_duration = std::max(seconds, 1e-3f);
    m_t = 0.0f;
    if (seconds <= 0.0f) { m_from = m_to; m_t = 1.0f; }
    setInterior(scene, m_to.interior);
    scene.setGroup(groupExterior, m_to.exterior);
    scene.setGroup(groupPool, m_to.pool);
    scene.setGroup(groupRoof, m_to.roof);
    scene.setGroup(groupStreet, m_to.street);
    scene.setGroup(groupFireplace, true);
    apply(scene, m_from, m_to, m_t);
    scene.probesDirty = true;
    m_probeTimer = 0.0f;
}

void VillaScene::update(Scene& scene, float dt) {
    if (m_t >= 1.0f) return;
    m_t = std::min(1.0f, m_t + dt / m_duration);
    apply(scene, m_from, m_to, m_t);
    // indirect light follows the sky: re-capture the interior probes during the fade
    m_probeTimer += dt;
    if (m_probeTimer > 0.75f || m_t >= 1.0f) { scene.probesDirty = true; m_probeTimer = 0.0f; }
    if (m_t >= 1.0f) {
        m_from = m_to;
        apply(scene, m_to, m_to, 1.0f);
    }
}

// =====================================================================================
// Build
// =====================================================================================
bool VillaScene::build(Scene& scene, Animator& animator, TextureCache& textures) {
    Timer timer;
    groupInterior = scene.addGroup("Entrance hall", false);
    interiorGroups = {groupInterior};
    groupExterior = scene.addGroup("Exterior lights", false);
    groupPool = scene.addGroup("Pool lights", false);
    groupFireplace = scene.addGroup("Fireplace", true);
    groupTV = scene.addGroup("TV", false);
    groupRadio = scene.addGroup("Radio", false);
    groupRoof = scene.addGroup("Rooftop lights", false);
    groupStreet = scene.addGroup("Street lights", false);
    groupCar = scene.addGroup("Car lights", false);
    groupFridge = scene.addGroup("Fridge light", false);
    groupOven = scene.addGroup("Oven", false);
    groupHob = scene.addGroup("Hob", false);
    for (int g : {groupFridge, groupOven, groupHob}) scene.groups[g].fadeSpeed = 8.0f;

    villa::Ctx c{scene, animator, textures, *this, arch::MatFactory{textures}, {}, {}, {}, m_placements};
    loading::report(0.03f, "Materials");
    villa::buildMaterials(c);
    loading::report(0.12f, "Architecture");
    SceneNode* archNode = scene.root.addChild("villa architecture (procedural)");
    villa::buildArchitecture(c, archNode);
    loading::report(0.22f, "Interior and furniture");
    SceneNode* intNode = scene.root.addChild("villa interior (procedural)");
    villa::buildInterior(c, intNode);
    loading::report(0.42f, "Garden, coast and road");
    SceneNode* siteNode = scene.root.addChild("site (procedural)");
    villa::buildSite(c, siteNode);
    loading::report(0.66f, "Roof terrace");
    villa::buildRooftop(c, scene.root.addChild("roof terrace"));
    villa::buildSmartHome(c, siteNode);

    // ---- environment: four HDRI skies for the time-of-day cycle -------------------------
    auto sky = [](const char* name, const char* file, bool align, glm::vec2 target) {
        SkySetup s;
        s.name = name;
        s.hdriPath = paths::asset(std::string("hdri/") + file);
        s.alignSun = align;
        s.sunTargetXZ = target;
        return s;
    };
    scene.environment.skies = {
        sky("afternoon", "qwantani_afternoon_puresky_4k.hdr", true, {-0.45f, 0.89f}),   // sun south-south-west
        sky("sunset", "qwantani_sunset_puresky_4k.hdr", true, {-0.88f, 0.47f}),         // low sun in the west
        sky("blue hour", "qwantani_dusk_2_puresky_4k.hdr", true, {-0.9f, 0.43f}),       // afterglow on the west
        sky("night", "qwantani_night_puresky_4k.hdr", false, {0.0f, 1.0f}),
        sky("overcast", "kloofendal_overcast_puresky_4k.hdr", false, {0.0f, 1.0f}),   // Phase 8: rain light
    };
    scene.environment.overcastSky = 4;
    scene.sun.angularRadius = 0.0075f;
    scene.shadowBounds = AABB{{-14.0f, -1.6f, -12.0f}, {18.0f, 10.8f, 21.0f}};   // Phase 5: + roof terrace
    // coarse cascade: the whole estate and the loop road (centre line +-31.5 x -46..50, falling
    // to y -4 at the south corners). Ground below the cascade's light-space depth range read as
    // shadowed - a dark band with a ragged edge across the road where it dips past y -2.
    scene.siteBounds = AABB{{-42.0f, -5.0f, -53.0f}, {42.0f, 16.0f, 57.0f}};

    // ---- light probes (one per room; boxes = room volumes) ------------------------------
    using villa::C1; using villa::C2; using villa::F1;
    scene.probes = {
        {"living room", {-7.0f, 2.2f, 0.5f}, AABB{{-10.7f, -0.05f, -5.7f}, {-3.0f, C2, 5.85f}}},
        {"entrance hall", {-1.6f, 1.6f, -2.0f}, AABB{{-3.0f, -0.05f, -5.7f}, {1.0f, C1, 5.85f}}},
        {"stairwell", {0.4f, 4.6f, 2.6f}, AABB{{-0.2f, C1, -0.35f}, {1.0f, C2, 5.85f}}},
        {"kitchen & dining", {5.4f, 1.6f, 0.0f}, AABB{{1.15f, -0.05f, -5.7f}, {9.7f, C1, 5.85f}}},
        {"gallery", {-1.6f, F1 + 1.5f, -2.0f}, AABB{{-3.0f, F1 - 0.05f, -5.7f}, {1.0f, C2, 5.85f}}},
        {"corridor", {5.4f, F1 + 1.4f, -0.7f}, AABB{{1.15f, F1 - 0.05f, -1.4f}, {9.7f, C2, 0.0f}}},
        {"master bedroom", {3.8f, F1 + 1.5f, 2.9f}, AABB{{1.15f, F1 - 0.05f, 0.15f}, {6.4f, C2, 5.85f}}},
        {"bedroom 2", {8.1f, F1 + 1.5f, 2.9f}, AABB{{6.55f, F1 - 0.05f, 0.15f}, {9.7f, C2, 5.85f}}},
        {"master bath", {3.8f, F1 + 1.5f, -3.6f}, AABB{{1.15f, F1 - 0.05f, -5.7f}, {6.4f, C2, -1.55f}}},
        {"bath 2", {8.1f, F1 + 1.5f, -3.6f}, AABB{{6.55f, F1 - 0.05f, -5.7f}, {9.7f, C2, -1.55f}}},
        {"garage", {13.2f, 1.5f, -2.2f}, AABB{{10.3f, -0.05f, -5.7f}, {16.2f, villa::GH - 0.05f, 1.2f}}},
    };

    // ---- viewpoints (V cycles) and the cinematic walkthrough -----------------------------
    // Defined as eye + look-at target; yaw / pitch follow from the camera convention
    // forward = (sin yaw cos pitch, sin pitch, -cos yaw cos pitch).
    auto look = [](const char* name, glm::vec3 eye, glm::vec3 target, float fov) {
        glm::vec3 d = glm::normalize(target - eye);
        return CameraBookmark{name, eye, glm::degrees(std::atan2(d.x, -d.z)), glm::degrees(std::asin(d.y)), fov};
    };
    scene.bookmarks = {
        look("Garden: villa and pool", {11.5f, 1.6f, 29.0f}, {-2.0f, 2.2f, 6.0f}, 54.0f),
        look("Terrace lounge", {10.5f, 1.65f, 16.5f}, {-4.0f, 1.4f, 7.0f}, 62.0f),
        look("Living room", {-3.8f, 1.55f, 4.8f}, {-9.0f, 1.7f, -3.0f}, 66.0f),
        look("Fireplace", {-6.9f, 1.45f, 4.6f}, {-6.9f, 1.7f, -5.7f}, 60.0f),
        look("Gallery & stair", {-9.6f, 1.6f, 4.6f}, {-0.5f, 3.4f, -0.5f}, 66.0f),
        look("Kitchen", {8.8f, 1.6f, 4.6f}, {4.5f, 0.9f, -3.5f}, 64.0f),
        look("Dining to terrace", {2.2f, 1.55f, -0.8f}, {6.5f, 1.1f, 8.0f}, 64.0f),
        look("Master bedroom", {1.75f, F1 + 1.6f, 5.3f}, {4.6f, F1 + 0.7f, 1.0f}, 66.0f),
        look("Master bath", {5.3f, F1 + 1.6f, -1.9f}, {2.4f, F1 + 0.7f, -5.2f}, 68.0f),
        look("Balcony", {9.3f, F1 + 1.65f, 7.9f}, {-3.0f, F1 + 0.6f, 7.0f}, 64.0f),
        look("Entrance & driveway", {7.0f, 1.65f, -24.0f}, {-1.0f, 2.6f, -6.0f}, 56.0f),
        look("Aerial", {30.0f, 17.0f, 34.0f}, {0.0f, 0.0f, 6.0f}, 48.0f),
    };
    // cinematic walkthrough: driveway -> entrance -> living room -> stair -> bedroom ->
    // balcony -> over the terrace -> garden -> aerial. The tour opens the doors it passes.
    m_tour = {
        look("", {8.0f, 1.8f, -30.0f}, {0.0f, 2.0f, -6.0f}, 58.0f),
        look("", {1.0f, 1.7f, -14.0f}, {-1.2f, 1.8f, -6.0f}, 58.0f),
        look("", {-1.15f, 1.65f, -7.5f}, {-1.15f, 1.6f, 0.0f}, 62.0f),
        look("", {-1.4f, 1.65f, -2.5f}, {-8.0f, 1.5f, 0.0f}, 66.0f),
        look("", {-5.0f, 1.6f, 2.5f}, {-7.0f, 1.6f, -5.7f}, 66.0f),
        look("", {-7.5f, 1.6f, 4.0f}, {-2.0f, 3.6f, 0.0f}, 66.0f),
        look("", {-1.0f, 1.65f, 5.3f}, {0.4f, 3.0f, 0.0f}, 66.0f),
        look("", {0.4f, 1.9f, 5.4f}, {0.4f, 3.6f, -1.0f}, 66.0f),
        look("", {0.4f, F1 + 1.65f, -0.9f}, {5.0f, F1 + 1.5f, -0.7f}, 66.0f),
        look("", {2.0f, F1 + 1.65f, -0.7f}, {3.8f, F1 + 1.0f, 3.0f}, 66.0f),
        look("", {2.0f, F1 + 1.6f, 1.6f}, {4.5f, F1 + 1.2f, 5.5f}, 66.0f),
        look("", {4.4f, F1 + 1.6f, 4.8f}, {4.4f, F1 + 1.2f, 9.0f}, 64.0f),
        look("", {4.4f, F1 + 1.7f, 7.6f}, {-4.0f, 1.5f, 14.0f}, 62.0f),
        look("", {2.0f, 5.0f, 14.0f}, {-6.0f, 0.0f, 10.0f}, 60.0f),
        look("", {-2.0f, 1.45f, 21.0f}, {-4.0f, 1.3f, 8.0f}, 58.0f),      // lawn is lower in Phase 4
        look("", {12.0f, 1.1f, 28.5f}, {-2.0f, 2.0f, 4.0f}, 54.0f),
        look("", {30.0f, 17.0f, 34.0f}, {0.0f, 0.0f, 6.0f}, 48.0f),
        // Phase 5: over the south railing onto the roof terrace, along it into the sunset,
        // then out over the loop road to the coast
        look("", {16.0f, 12.5f, 18.0f}, {2.0f, 8.0f, 3.0f}, 50.0f),
        look("", {5.0f, 9.6f, 11.0f}, {0.0f, 8.2f, 2.5f}, 56.0f),
        look("", {7.3f, 8.75f, 7.75f}, {-4.0f, 8.0f, 2.0f}, 62.0f),
        look("", {6.0f, 8.75f, 7.8f}, {-8.0f, 8.4f, 7.0f}, 64.0f),
        look("", {2.0f, 14.0f, 22.0f}, {0.0f, -6.0f, 110.0f}, 55.0f),
        look("", {-30.0f, 26.0f, 70.0f}, {10.0f, -12.0f, 140.0f}, 50.0f),
    };

    // Phase 5 doorway audit: nothing may stand in the passage of a door (0.8 m each side of
    // the leaf line, knee to head height) - Phase 4 had furniture and a wall panel there.
    animator.update(0.0f, scene);   // places the door-leaf colliders
    for (const Interactive& it : animator.items()) {
        if (!it.hasCollisionBox || !it.node || it.colliderIndex < 0) continue;
        AABB leaf = scene.colliders[it.colliderIndex].box;
        if (!it.colliderFollowsNode || it.furniture) continue;   // sliders: checked visually; cabinets are no passage
        glm::vec3 mid = (leaf.min + leaf.max) * 0.5f;
        bool alongX = (leaf.max.x - leaf.min.x) > (leaf.max.z - leaf.min.z);
        AABB pass = leaf;
        if (alongX) { pass.min.z = mid.z - 0.8f; pass.max.z = mid.z + 0.8f; pass.min.x += 0.12f; pass.max.x -= 0.12f; }
        else { pass.min.x = mid.x - 0.8f; pass.max.x = mid.x + 0.8f; pass.min.z += 0.12f; pass.max.z -= 0.12f; }
        pass.min.y = leaf.min.y + 0.3f;
        pass.max.y = leaf.min.y + 2.0f;
        for (size_t i = 0; i < scene.colliders.size(); ++i) {
            const AABB& b = scene.colliders[i].box;
            if (static_cast<int>(i) == it.colliderIndex || !scene.colliders[i].enabled) continue;
            if (b.min.x < pass.max.x && b.max.x > pass.min.x && b.min.y < pass.max.y && b.max.y > pass.min.y && b.min.z < pass.max.z &&
                b.max.z > pass.min.z)
                LOG_WARN("door audit: '%s' blocks the passage of '%s'", scene.colliders[i].name.c_str(), it.name.c_str());
        }
    }
    {   // inventory of everything the player can operate (E prompt, U panel or hotkey)
        std::string list;
        for (const Interactive& it : animator.items()) list += (list.empty() ? "" : ", ") + it.key + (it.room.empty() ? "" : "@" + it.room);
        LOG_INFO("interactives: %zu: %s", animator.items().size(), list.c_str());
    }
    for (const Collider& col : scene.colliders)   // every box must be valid (std::clamp in Camera::collides)
        if (col.box.min.x > col.box.max.x || col.box.min.y > col.box.max.y || col.box.min.z > col.box.max.z)
            LOG_ERROR("collider '%s' has inverted bounds", col.name.c_str());

    textures.flush();
    exportLayout(scene, paths::output("export") + "villa_layout.json");
    LOG_INFO("villa built in %.2f s: %zu procedural triangles, %zu imported triangles, %zu colliders, %zu walk surfaces, %zu lights, %zu probes",
             timer.elapsed(), proceduralTriangles, importedTriangles, scene.colliders.size(), scene.walkSurfaces.size(),
             scene.lights.size(), scene.probes.size());
    return true;
}

// =====================================================================================
// Export (Blender validation + Unity HDRP port)
// =====================================================================================
void VillaScene::exportLayout(const Scene& scene, const std::string& path) const {
    std::ofstream f(path);
    if (!f) { LOG_WARN("cannot write %s", path.c_str()); return; }
    f.setf(std::ios::fixed);
    f.precision(4);
    auto v3 = [&](glm::vec3 v) { std::ostringstream s; s.setf(std::ios::fixed); s.precision(4); s << "[" << v.x << ", " << v.y << ", " << v.z << "]"; return s.str(); };
    f << "{\n  \"units\": \"metres\",\n  \"axes\": \"OpenGL: +X east, +Y up, +Z south; Unity: same (left-handed => negate Z)\",\n";
    f << "  \"models\": [\n";
    for (size_t i = 0; i < m_placements.size(); ++i) {
        const Placement& p = m_placements[i];
        f << "    {\"file\": \"" << p.file << "\", \"category\": \"" << p.category << "\", \"position\": " << v3(p.position)
          << ", \"yaw_deg\": " << p.yawDeg << ", \"scale\": " << p.scale << ", \"bounds_min\": " << v3(p.bounds.min)
          << ", \"bounds_max\": " << v3(p.bounds.max) << "}" << (i + 1 < m_placements.size() ? "," : "") << "\n";
    }
    f << "  ],\n  \"lights\": [\n";
    for (size_t i = 0; i < scene.lights.size(); ++i) {
        const LocalLight& l = scene.lights[i];
        bool spot = l.cosOuter > -1.0f;
        f << "    {\"name\": \"" << l.name << "\", \"type\": \"" << (spot ? "spot" : "point") << "\", \"group\": \""
          << scene.groups[l.group].name << "\", \"position\": " << v3(l.position) << ", \"direction\": " << v3(l.direction)
          << ", \"color\": " << v3(l.color) << ", \"intensity\": " << l.intensity << ", \"range\": " << l.range
          << ", \"outer_deg\": " << (spot ? glm::degrees(std::acos(l.cosOuter)) : 180.0f) << ", \"shadow\": "
          << (l.castShadow ? "true" : "false") << "}" << (i + 1 < scene.lights.size() ? "," : "") << "\n";
    }
    f << "  ],\n  \"probes\": [\n";
    for (size_t i = 0; i < scene.probes.size(); ++i) {
        const ProbeVolume& p = scene.probes[i];
        f << "    {\"name\": \"" << p.name << "\", \"capture\": " << v3(p.capturePosition) << ", \"min\": " << v3(p.box.min)
          << ", \"max\": " << v3(p.box.max) << "}" << (i + 1 < scene.probes.size() ? "," : "") << "\n";
    }
    f << "  ],\n  \"walk_surfaces\": [\n";
    for (size_t i = 0; i < scene.walkSurfaces.size(); ++i)
        f << "    [" << v3(scene.walkSurfaces[i].min) << ", " << v3(scene.walkSurfaces[i].max) << "]"
          << (i + 1 < scene.walkSurfaces.size() ? "," : "") << "\n";
    // static collision boxes (walls, furniture) and a 1 m terrain height grid: used by the
    // Blender layout validation (tools/blender/validate_layout.py) and by the Unity rebuild
    f << "  ],\n  \"colliders\": [\n";
    for (size_t i = 0; i < scene.colliders.size(); ++i)
        f << "    {\"name\": \"" << scene.colliders[i].name << "\", \"min\": " << v3(scene.colliders[i].box.min)
          << ", \"max\": " << v3(scene.colliders[i].box.max) << "}" << (i + 1 < scene.colliders.size() ? "," : "") << "\n";
    f << "  ],\n  \"static_boxes\": [\n";
    for (size_t i = 0; i < scene.staticBoxes.size(); ++i)
        f << "    [" << v3(scene.staticBoxes[i].min) << ", " << v3(scene.staticBoxes[i].max) << "]"
          << (i + 1 < scene.staticBoxes.size() ? "," : "") << "\n";
    f << "  ],\n  \"terrain\": {\"x0\": -40, \"z0\": -40, \"step\": 1, \"n\": 81, \"heights\": [";
    for (int j = 0; j <= 80; ++j)
        for (int i = 0; i <= 80; ++i)
            f << (i + j ? ", " : "") << (scene.terrainHeight ? scene.terrainHeight(-40.0f + i, -40.0f + j) : 0.0f);
    f << "]},\n  \"bookmarks\": [\n";
    for (size_t i = 0; i < scene.bookmarks.size(); ++i) {
        const CameraBookmark& b = scene.bookmarks[i];
        f << "    {\"name\": \"" << b.name << "\", \"position\": " << v3(b.position) << ", \"yaw_deg\": " << b.yawDeg
          << ", \"pitch_deg\": " << b.pitchDeg << ", \"fov_deg\": " << b.fovDeg << "}" << (i + 1 < scene.bookmarks.size() ? "," : "") << "\n";
    }
    f << "  ]\n}\n";
    LOG_INFO("layout exported: %s (%zu models, %zu lights)", path.c_str(), m_placements.size(), scene.lights.size());
}

} // namespace sv
