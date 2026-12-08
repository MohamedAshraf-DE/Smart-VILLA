#pragma once
// ArchKit - the procedural architecture toolkit used to build the villa.
//
// Every wall, slab, floor tile, stair tread, glazing bar and balustrade of the villa is
// generated here from OpenGL triangles (MeshBuilder boxes) and placed with explicit
// coordinates / transformations; imported models are only furniture, plants and cars.
//
//   Arch          collects boxes per material -> one mesh (one batch) per material and
//                 node, and registers colliders (walls) and walk surfaces (floors, treads)
//   wall          a wall segment with rectangular openings (doors / windows) cut out
//   tileFloor     a floor of individual tiles on a fixed grid (joints aligned across
//                 rooms, each tile shows a different part of the stone texture)
//   glazing       floor-to-ceiling glass with slim mullions / transoms
//   straightStair floating cantilevered stair (treads + walk surfaces)
//   glassRail     frameless glass balustrade with a slim top channel
#include "render/Material.h"
#include "render/Primitives.h"
#include "render/Texture.h"
#include "scene/Scene.h"

#include <map>
#include <string>
#include <vector>

namespace sv::arch {

using glm::vec2;
using glm::vec3;

struct MatFactory {
    TextureCache& tc;
    TexturePtr t(const std::string& rel, TexUsage u);
    // Poly Haven naming: textures/<id>/<id>_<map>_2k.jpg ; ambientCG: <id>_2K-JPG_<Map>.jpg
    MaterialPtr polyHaven(const std::string& id, float tileMeters, bool ao = false);
    MaterialPtr ambientCG(const std::string& id, float tileMeters);
    MaterialPtr plain(const std::string& name, vec3 color, float roughness, float metallic = 0.0f);
};

enum Flags : unsigned { None = 0, Collide = 1, Walk = 2, NoShadow = 4 };

class Arch {
public:
    Arch(Scene& scene, size_t* triangleCounter) : m_scene(scene), m_tris(triangleCounter) {}

    MeshBuilder& of(const MaterialPtr& m);
    // box between two corners (any order)
    void box(const MaterialPtr& m, vec3 a, vec3 b, unsigned flags = None, unsigned faces = MeshBuilder::All);
    // box with a different UV offset (texture variation) - used for tiles and cladding boards
    void boxUV(const MaterialPtr& m, vec3 a, vec3 b, vec2 uvOffset, bool rotate90 = false, unsigned faces = MeshBuilder::All);
    void collider(const std::string& name, vec3 a, vec3 b);
    void walk(vec3 a, vec3 b);   // top face of [a, b] is walkable

    // Wall along X (axis 0: from a0 to a1 at z in [t0, t1]) or along Z (axis 2: x in [t0, t1]).
    struct Opening { float a0, a1, y0, y1; };
    void wall(const MaterialPtr& m, int axis, float a0, float a1, float t0, float t1, float y0, float y1,
              const std::vector<Opening>& openings = {}, unsigned flags = Collide);

    // Individual tiles on a grid anchored at 'origin' (so joints line up across rooms and
    // the terrace), clipped to [x0, x1] x [z0, z1]; tiles are tileW (x) by tileD (z), joint
    // width 'joint', top at y, thickness 'thick'; a grout bed fills the joints.
    void tileFloor(const MaterialPtr& tile, const MaterialPtr& grout, float x0, float x1, float z0, float z1,
                   float y, vec2 tileSize, float joint, vec2 origin = vec2(0.0f), float thick = 0.03f,
                   bool walkable = true, unsigned seed = 1, bool staggered = false);

    // Glass wall in the plane z = c (axis 0, spanning x a0..a1) or x = c (axis 2): frame
    // members 'frame' wide, mullions at most 'maxPane' apart, optional transom heights.
    void glazing(const MaterialPtr& glass, const MaterialPtr& frame, int axis, float a0, float a1, float c,
                 float y0, float y1, float maxPane, const std::vector<float>& transoms = {}, bool collide = true);

    // Frameless glass balustrade along a line (axis 0 or 2) at height y (floor), 1.05 m tall.
    void glassRail(const MaterialPtr& glass, const MaterialPtr& metal, int axis, float a0, float a1, float c, float y);

    // Floating straight stair rising along +Z or -Z (dir = +1/-1) from (x0..x1, zStart, y0)
    // with 'risers' steps of riser height rise and going 'tread'. Adds treads as walk surfaces
    // and colliders, LED strip under each nosing if led is given.
    void straightStair(const MaterialPtr& treadMat, const MaterialPtr& led, float x0, float x1, float zStart, int dir,
                       float y0, int risers, float rise, float tread, float thickness = 0.08f);

    void flush(SceneNode* node);
    size_t triangles() const { return *m_tris; }
    Scene& scene() { return m_scene; }

private:
    Scene& m_scene;
    size_t* m_tris;
    std::map<const Material*, std::pair<MaterialPtr, MeshBuilder>> m_parts;
    std::vector<const Material*> m_order;
};

glm::quat yawQuat(float deg);
float hash01(unsigned a, unsigned b = 0);   // deterministic pseudo-random [0,1)

} // namespace sv::arch
