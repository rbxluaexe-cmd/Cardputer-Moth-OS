// JANUS 3D: build scenes in code and write them as .j3d (tools, tests, the device bench).
// Uses std::vector / std::string, so it allocates freely: use it at load time only, never per frame.
// Typical use:  SceneBuilder b; int cube = b.box("cube", {1,1,1}, RED); b.object("c1", cube, {0,0.5f,0});
//               std::vector<uint8_t> bytes = b.write();  scene.load_memory(bytes.data(), bytes.size());
#pragma once
#include <string>
#include <vector>

#include "jx_3d.h"

namespace jx::g3d {

class SceneBuilder {
public:
    struct MeshB {
        std::string name;
        std::vector<Vec3> v;
        std::vector<Tri> t;
    };
    struct ObjB {
        std::string name;
        int mesh = -1;          // -1 = no mesh (marker)
        uint16_t flags = 0;     // ObjFlags (file flags only)
        uint32_t tags = 0;
        Vec3 pos;
        Quat rot;
        Vec3 scale{1, 1, 1};
    };
    std::vector<MeshB> meshes;
    std::vector<ObjB> objects;
    std::vector<std::string> tags;
    Camera camera;
    Env env;

    int add_mesh(const char *name = nullptr);
    int vert(int mesh, Vec3 p);
    void tri(int mesh, int a, int b, int c, Color col);            // CCW seen from the front
    void quad(int mesh, int a, int b, int c, int d, Color col);    // a,b,c,d CCW -> two triangles
    int object(const char *name, int mesh, Vec3 pos, Quat rot = {}, Vec3 scale = {1, 1, 1}, uint16_t flags = 0,
               uint32_t tag_mask = 0);
    uint32_t tag(const char *name);                                 // bit mask for this tag name (added if new)

    // ---- primitives (each returns a new mesh index) ----
    int box(const char *name, Vec3 size, Color c);                  // centred on the origin
    int box6(const char *name, Vec3 size, const Color c[6]);        // faces +X -X +Y -Y +Z -Z
    int pyramid(const char *name, float base, float height, Color c);   // base on y=0
    int prism_roof(const char *name, Vec3 size, Color roof, Color gable);  // gable roof, ridge along X, base y=0
    int cylinder(const char *name, float r, float h, int seg, Color side, Color cap);   // base y=0
    int cone(const char *name, float r, float h, int seg, Color side, Color base);      // base y=0
    int ico(const char *name, float r, int subdiv, Color c, float jitter = 0, uint32_t seed = 1);  // 20*4^subdiv tris
    // nx*nz cells of size cell, centred on the origin, y = height(x,z); colour per triangle from colour(x,z,y)
    int grid(const char *name, int nx, int nz, float cell, float (*height)(float x, float z, void *u),
             Color (*colour)(float x, float z, float y, void *u), void *user);

    // ---- output ----
    const char *validate() const;                     // nullptr if write() will succeed
    std::vector<uint8_t> write() const;               // .j3d bytes; empty if validate() fails
    bool save(const char *path) const;
};

// The standard ~600-visible-triangle scene (terrain, houses, trees, rocks) used by the simulator and "g3d bench".
void build_bench_scene(SceneBuilder &b);

}  // namespace jx::g3d
