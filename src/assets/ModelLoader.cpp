#include "assets/ModelLoader.h"

#include <meshoptimizer.h>

#include "core/Log.h"
#include "core/Timer.h"

#include <assimp/GltfMaterial.h>
#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <algorithm>
#include <filesystem>
#include <unordered_map>

namespace sv {

namespace {

struct LoadContext {
    const aiScene* scene = nullptr;
    std::string directory;
    std::string modelPath;
    TextureCache* textures = nullptr;
    std::vector<std::shared_ptr<Mesh>> meshes;          // indexed like scene->mMeshes
    std::vector<MaterialPtr> materials;                 // indexed like scene->mMaterials
    float farLod = 0.0f;
    ModelStats stats;
};

TexturePtr fetchTexture(LoadContext& ctx, const aiMaterial* m, aiTextureType type, TexUsage usage,
                        aiUVTransform* uvTransform = nullptr) {
    if (m->GetTextureCount(type) == 0) return nullptr;
    aiString path;
    if (m->GetTexture(type, 0, &path) != AI_SUCCESS) return nullptr;
    if (uvTransform) m->Get(AI_MATKEY_UVTRANSFORM(type, 0), *uvTransform);
    std::string p = path.C_Str();
    if (const aiTexture* emb = ctx.scene->GetEmbeddedTexture(p.c_str())) {
        if (emb->mHeight == 0) {   // compressed (png/jpg) bytes
            return ctx.textures->requestFromMemory(ctx.modelPath + p, reinterpret_cast<const unsigned char*>(emb->pcData),
                                                   emb->mWidth, usage);
        }
        LOG_WARN("uncompressed embedded texture in %s not supported", ctx.modelPath.c_str());
        return nullptr;
    }
    std::replace(p.begin(), p.end(), '\\', '/');
    return ctx.textures->request(ctx.directory + p, usage);
}

MaterialPtr convertMaterial(LoadContext& ctx, const aiMaterial* m) {
    auto mat = std::make_shared<Material>();
    aiString name;
    m->Get(AI_MATKEY_NAME, name);
    mat->name = name.C_Str();

    aiColor4D base(1, 1, 1, 1);
    if (m->Get(AI_MATKEY_BASE_COLOR, base) != AI_SUCCESS) m->Get(AI_MATKEY_COLOR_DIFFUSE, base);
    mat->baseColor = glm::vec4(base.r, base.g, base.b, base.a);
    float metallic = 0.0f, roughness = 1.0f;
    if (m->Get(AI_MATKEY_METALLIC_FACTOR, metallic) == AI_SUCCESS) mat->metallic = metallic;
    if (m->Get(AI_MATKEY_ROUGHNESS_FACTOR, roughness) == AI_SUCCESS) mat->roughness = roughness;

    mat->albedoMap = fetchTexture(ctx, m, aiTextureType_BASE_COLOR, TexUsage::Color);
    if (!mat->albedoMap) mat->albedoMap = fetchTexture(ctx, m, aiTextureType_DIFFUSE, TexUsage::Color);

    aiUVTransform nt;
    mat->normalMap = fetchTexture(ctx, m, aiTextureType_NORMALS, TexUsage::Normal, &nt);
    if (mat->normalMap) {
        mat->normalUVScale = glm::vec2(nt.mScaling.x, nt.mScaling.y);
        float s = 1.0f;
        if (m->Get(AI_MATKEY_GLTF_TEXTURE_SCALE(aiTextureType_NORMALS, 0), s) == AI_SUCCESS) mat->normalScale = s;
    }

    // glTF metallicRoughness: G = roughness, B = metallic (multiplied by the factors)
    TexturePtr mr = fetchTexture(ctx, m, aiTextureType_GLTF_METALLIC_ROUGHNESS, TexUsage::Linear);
    if (!mr) mr = fetchTexture(ctx, m, aiTextureType_UNKNOWN, TexUsage::Linear);
    if (!mr) mr = fetchTexture(ctx, m, aiTextureType_DIFFUSE_ROUGHNESS, TexUsage::Linear);
    if (mr) {
        mat->roughnessMap = mr; mat->roughnessChannel = 1;
        mat->metallicMap = mr;  mat->metallicChannel = 2;
    }
    // glTF occlusion (Assimp reports it as LIGHTMAP): R channel
    TexturePtr ao = fetchTexture(ctx, m, aiTextureType_LIGHTMAP, TexUsage::Linear);
    if (!ao) ao = fetchTexture(ctx, m, aiTextureType_AMBIENT_OCCLUSION, TexUsage::Linear);
    if (ao) { mat->occlusionMap = ao; mat->occlusionChannel = 0; }

    aiColor3D em(0, 0, 0);
    if (m->Get(AI_MATKEY_COLOR_EMISSIVE, em) == AI_SUCCESS) mat->emissive = glm::vec3(em.r, em.g, em.b);
    float emi = 1.0f;
    if (m->Get(AI_MATKEY_EMISSIVE_INTENSITY, emi) == AI_SUCCESS) mat->emissiveIntensity = emi;
    mat->emissiveMap = fetchTexture(ctx, m, aiTextureType_EMISSIVE, TexUsage::Color);

    // glTF extensions: clear coat (car paint), sheen (fabric), transmission (glass)
    float cc = 0.0f, ccr = 0.0f;
    if (m->Get(AI_MATKEY_CLEARCOAT_FACTOR, cc) == AI_SUCCESS) mat->clearcoat = cc;
    if (m->Get(AI_MATKEY_CLEARCOAT_ROUGHNESS_FACTOR, ccr) == AI_SUCCESS) mat->clearcoatRoughness = ccr;
    aiColor3D sheen(0, 0, 0);
    float sheenR = 0.0f;
    if (m->Get(AI_MATKEY_SHEEN_COLOR_FACTOR, sheen) == AI_SUCCESS) mat->sheenColor = glm::vec3(sheen.r, sheen.g, sheen.b);
    if (m->Get(AI_MATKEY_SHEEN_ROUGHNESS_FACTOR, sheenR) == AI_SUCCESS) mat->sheenRoughness = std::max(sheenR, 0.05f);
    if (glm::length(mat->sheenColor) < 1e-4f) mat->sheenRoughness = 0.0f;
    float transmission = 0.0f;
    if (m->Get(AI_MATKEY_TRANSMISSION_FACTOR, transmission) == AI_SUCCESS && transmission > 0.0f) {
        mat->alphaMode = AlphaMode::Glass;
        mat->transmission = transmission;
        mat->castShadow = false;
    }

    aiString alphaMode;
    if (m->Get(AI_MATKEY_GLTF_ALPHAMODE, alphaMode) == AI_SUCCESS) {
        std::string a = alphaMode.C_Str();
        if (a == "MASK" || a == "BLEND") mat->alphaMode = AlphaMode::Mask;   // foliage cut-outs -> alpha test
        float cutoff = 0.5f;
        if (m->Get(AI_MATKEY_GLTF_ALPHACUTOFF, cutoff) == AI_SUCCESS) mat->alphaCutoff = cutoff;
    }
    int twoSided = 0;
    if (m->Get(AI_MATKEY_TWOSIDED, twoSided) == AI_SUCCESS) mat->doubleSided = twoSided != 0;

    std::string lname = mat->name;
    std::transform(lname.begin(), lname.end(), lname.begin(), ::tolower);
    if (lname.find("leaves") != std::string::npos || lname.find("leaf") != std::string::npos)
        mat->shading = ShadingModel::Foliage;
    if (lname.find("glass") != std::string::npos) {
        mat->alphaMode = AlphaMode::Glass;
        mat->transmission = 0.9f;
        mat->castShadow = false;
    }
    return mat;
}

// Leaf-card thinning: connected components (cards) are kept with probability 'keep' and
// scaled about their centroid by 1/sqrt(keep), so the canopy keeps its coverage.
void thinCards(std::vector<Vertex>& verts, std::vector<uint32_t>& idx, float keep) {
    std::vector<uint32_t> parent(verts.size());
    for (uint32_t i = 0; i < parent.size(); ++i) parent[i] = i;
    std::function<uint32_t(uint32_t)> find = [&](uint32_t x) {
        while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; }
        return x;
    };
    for (size_t t = 0; t + 2 < idx.size(); t += 3) {
        uint32_t a = find(idx[t]), b = find(idx[t + 1]), c = find(idx[t + 2]);
        parent[b] = a;
        parent[find(c)] = a;
    }
    std::vector<glm::vec3> sum(verts.size(), glm::vec3(0.0f));
    std::vector<int> cnt(verts.size(), 0);
    for (uint32_t v = 0; v < verts.size(); ++v) { uint32_t r = find(v); sum[r] += verts[v].position; ++cnt[r]; }
    auto kept = [&](uint32_t r) { uint32_t h = r * 2654435761u; h ^= h >> 15; return (h % 10000) < keep * 10000.0f; };
    std::vector<uint32_t> out;
    for (size_t t = 0; t + 2 < idx.size(); t += 3)
        if (kept(find(idx[t]))) out.insert(out.end(), {idx[t], idx[t + 1], idx[t + 2]});
    const float s = std::min(1.0f / std::sqrt(std::max(keep, 0.01f)), 2.6f);
    for (uint32_t v = 0; v < verts.size(); ++v) {
        uint32_t r = find(v);
        if (!kept(r) || cnt[r] < 3) continue;
        glm::vec3 c = sum[r] / static_cast<float>(cnt[r]);
        verts[v].position = c + (verts[v].position - c) * s;
    }
    idx.swap(out);
}

std::shared_ptr<Mesh> convertMesh(const aiMesh* am, ModelStats& stats, const Material* mat, float farLod, bool obstacle) {
    std::vector<Vertex> verts(am->mNumVertices);
    for (unsigned i = 0; i < am->mNumVertices; ++i) {
        Vertex& v = verts[i];
        v.position = {am->mVertices[i].x, am->mVertices[i].y, am->mVertices[i].z};
        v.normal = am->mNormals ? glm::vec3(am->mNormals[i].x, am->mNormals[i].y, am->mNormals[i].z) : glm::vec3(0, 1, 0);
        v.uv = am->mTextureCoords[0] ? glm::vec2(am->mTextureCoords[0][i].x, am->mTextureCoords[0][i].y) : glm::vec2(0.0f);
        if (am->mTangents && am->mBitangents) {
            glm::vec3 t(am->mTangents[i].x, am->mTangents[i].y, am->mTangents[i].z);
            glm::vec3 b(am->mBitangents[i].x, am->mBitangents[i].y, am->mBitangents[i].z);
            float len = glm::length(t);
            t = len > 1e-8f ? t / len : glm::vec3(1, 0, 0);
            float w = glm::dot(glm::cross(v.normal, t), b) < 0.0f ? -1.0f : 1.0f;
            v.tangent = glm::vec4(t, w);
        } else {
            glm::vec3 t = std::abs(v.normal.y) < 0.99f ? glm::normalize(glm::cross(glm::vec3(0, 1, 0), v.normal)) : glm::vec3(1, 0, 0);
            v.tangent = glm::vec4(t, 1.0f);
        }
    }
    // Phase 9 vegetation: branch pivot, branch id, twig hinge and crown occlusion in three extra
    // UV sets (Assimp flips the second component of every UV set, undone here)
    std::vector<WindVertex> wind;
    if (am->mTextureCoords[1] && am->mTextureCoords[2] && am->mTextureCoords[3]) {
        wind.resize(verts.size());
        for (unsigned i = 0; i < am->mNumVertices; ++i) {
            const aiVector3D &a = am->mTextureCoords[1][i], &b = am->mTextureCoords[2][i], &c = am->mTextureCoords[3][i];
            wind[i] = {{a.x, 1.0f - a.y, b.x, 1.0f - b.y}, {c.x, 1.0f - c.y}};
        }
    }
    std::vector<uint32_t> idx;
    idx.reserve(am->mNumFaces * 3);
    for (unsigned f = 0; f < am->mNumFaces; ++f) {
        const aiFace& face = am->mFaces[f];
        if (face.mNumIndices != 3) continue;   // points/lines left over after triangulation
        idx.insert(idx.end(), {face.mIndices[0], face.mIndices[1], face.mIndices[2]});
    }
    stats.sourceTriangles += idx.size() / 3;
    if (farLod > 0.0f && idx.size() >= 3 * 64) {
        bool foliage = mat && (mat->alphaMode == AlphaMode::Mask || mat->shading == ShadingModel::Foliage);
        if (foliage) {
            thinCards(verts, idx, std::clamp(farLod * 1.6f, 0.06f, 1.0f));
        } else {
            std::vector<uint32_t> out(idx.size());
            size_t target = std::max<size_t>(3 * 12, static_cast<size_t>(idx.size() * farLod) / 3 * 3);
            float err = 0.0f;
            size_t n = meshopt_simplify(out.data(), idx.data(), idx.size(), &verts[0].position.x, verts.size(), sizeof(Vertex), target, 0.05f, 0, &err);
            if (n > target * 2)   // topology prevented it (many open borders): cluster-based fallback
                n = meshopt_simplifySloppy(out.data(), idx.data(), idx.size(), &verts[0].position.x, verts.size(), sizeof(Vertex), target, 0.05f, &err);
            out.resize(n);
            idx.swap(out);
        }
    }
    // GPU-friendly ordering (meshoptimizer): post-transform vertex cache, then overdraw
    // (front-to-back clusters), then vertex fetch locality (vertices in first-use order).
    if (!idx.empty()) {
        meshopt_optimizeVertexCache(idx.data(), idx.data(), idx.size(), verts.size());
        meshopt_optimizeOverdraw(idx.data(), idx.data(), idx.size(), &verts[0].position.x, verts.size(), sizeof(Vertex), 1.05f);
        std::vector<unsigned int> remap(verts.size());
        const size_t used = meshopt_optimizeVertexFetchRemap(remap.data(), idx.data(), idx.size(), verts.size());
        meshopt_remapIndexBuffer(idx.data(), idx.data(), idx.size(), remap.data());
        meshopt_remapVertexBuffer(verts.data(), verts.data(), verts.size(), sizeof(Vertex), remap.data());
        if (!wind.empty()) {
            meshopt_remapVertexBuffer(wind.data(), wind.data(), wind.size(), sizeof(WindVertex), remap.data());
            wind.resize(used);
        }
        verts.resize(used);
    }
    stats.triangles += idx.size() / 3;
    auto mesh = std::make_shared<Mesh>();
    mesh->upload(verts, idx, wind);
    if (obstacle && !verts.empty()) {
        // Keep 26 extreme points from the actual scan, independent of the visual LOD.
        for (int x = -1; x <= 1; ++x)
            for (int y = -1; y <= 1; ++y)
                for (int z = -1; z <= 1; ++z) {
                    if (!x && !y && !z) continue;
                    glm::vec3 dir(x, y, z), best = verts.front().position;
                    for (const Vertex& v : verts)
                        if (glm::dot(v.position - best, dir) > 0.0f) best = v.position;
                    mesh->collisionPoints.push_back(best);
                }
    }
    return mesh;
}

std::unique_ptr<SceneNode> convertNode(LoadContext& ctx, const aiNode* an) {
    auto node = std::make_unique<SceneNode>(an->mName.C_Str());
    aiVector3D s, p;
    aiQuaternion q;
    an->mTransformation.Decompose(s, q, p);
    node->transform.position = {p.x, p.y, p.z};
    node->transform.rotation = glm::quat(q.w, q.x, q.y, q.z);
    node->transform.scale = {s.x, s.y, s.z};
    for (unsigned i = 0; i < an->mNumMeshes; ++i) {
        unsigned mi = an->mMeshes[i];
        const aiMesh* am = ctx.scene->mMeshes[mi];
        if (!ctx.meshes[mi]) {
            const auto& path = ctx.modelPath;
            bool obstacle = path.find("models/p8/") != std::string::npos && path.find("_lod0.glb") != std::string::npos &&
                            (path.find("/rock_") != std::string::npos || path.find("/deadwood/") != std::string::npos ||
                             path.find("/stump/") != std::string::npos);
            ctx.meshes[mi] = convertMesh(am, ctx.stats, ctx.materials[am->mMaterialIndex].get(), ctx.farLod, obstacle);
        }
        node->addMesh(ctx.meshes[mi], ctx.materials[am->mMaterialIndex]);
    }
    for (unsigned c = 0; c < an->mNumChildren; ++c) node->addChild(convertNode(ctx, an->mChildren[c]));
    return node;
}

} // namespace

std::unique_ptr<SceneNode> loadModel(const std::string& path, TextureCache& textures,
                                     const ModelLoadOptions& options, ModelStats* statsOut) {
    Timer timer;
    Assimp::Importer importer;
    const unsigned flags = aiProcess_Triangulate | aiProcess_GenSmoothNormals | aiProcess_CalcTangentSpace |
                           aiProcess_JoinIdenticalVertices | aiProcess_ImproveCacheLocality |
                           aiProcess_SortByPType | aiProcess_ValidateDataStructure;
    const aiScene* scene = importer.ReadFile(path, flags);
    if (!scene || !scene->mRootNode || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE)) {
        LOG_ERROR("Assimp failed to load %s: %s", path.c_str(), importer.GetErrorString());
        return nullptr;
    }
    LoadContext ctx;
    ctx.scene = scene;
    ctx.modelPath = path;
    ctx.directory = std::filesystem::path(path).parent_path().generic_string() + "/";
    ctx.textures = &textures;
    ctx.farLod = options.farLod;
    ctx.meshes.resize(scene->mNumMeshes);
    for (unsigned i = 0; i < scene->mNumMaterials; ++i) {
        MaterialPtr m = convertMaterial(ctx, scene->mMaterials[i]);
        if (options.materialOverride) options.materialOverride(*m);
        ctx.materials.push_back(m);
    }
    auto root = convertNode(ctx, scene->mRootNode);
    ctx.stats.meshes = scene->mNumMeshes;
    ctx.stats.materials = scene->mNumMaterials;
    ctx.stats.seconds = timer.elapsed();
    LOG_INFO("model %s: %zu meshes, %zu triangles, %zu materials, %.2f s",
             std::filesystem::path(path).filename().string().c_str(), ctx.stats.meshes, ctx.stats.triangles,
             ctx.stats.materials, ctx.stats.seconds);
    if (statsOut) *statsOut = ctx.stats;
    return root;
}

} // namespace sv
