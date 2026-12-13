// jx_3d scene builder, primitives and the .j3d writer.
#include <stdio.h>
#include <string.h>

#include <map>

#include "jx_3d_build.h"

namespace jx::g3d {

namespace {

uint32_t crc32_of(const uint8_t *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc;
}

struct Out {
    std::vector<uint8_t> &b;
    void u8(uint8_t v) { b.push_back(v); }
    void u16(uint16_t v)
    {
        b.push_back((uint8_t)v);
        b.push_back((uint8_t)(v >> 8));
    }
    void u32(uint32_t v)
    {
        for (int i = 0; i < 4; ++i) b.push_back((uint8_t)(v >> (8 * i)));
    }
    void f32(float f)
    {
        uint32_t u;
        memcpy(&u, &f, 4);
        u32(u);
    }
    void put_u32(size_t at, uint32_t v)
    {
        for (int i = 0; i < 4; ++i) b[at + i] = (uint8_t)(v >> (8 * i));
    }
    size_t begin_chunk(const char *id)
    {
        b.insert(b.end(), id, id + 4);
        u32(0);
        return b.size();
    }
    void end_chunk(size_t start)
    {
        put_u32(start - 4, (uint32_t)(b.size() - start));
        while (b.size() & 3) b.push_back(0);
    }
};

uint32_t g_seed;
float frand()   // 0..1, deterministic
{
    g_seed = g_seed * 1664525u + 1013904223u;
    return (float)(g_seed >> 8) * (1.0f / 16777216.0f);
}

}  // namespace

// ---------------------------------------------------------------------------------------------
int SceneBuilder::add_mesh(const char *name)
{
    meshes.push_back(MeshB{});
    if (name) meshes.back().name = name;
    return (int)meshes.size() - 1;
}

int SceneBuilder::vert(int mesh, Vec3 p)
{
    meshes[mesh].v.push_back(p);
    return (int)meshes[mesh].v.size() - 1;
}

void SceneBuilder::tri(int mesh, int a, int b, int c, Color col)
{
    meshes[mesh].t.push_back(Tri{(uint16_t)a, (uint16_t)b, (uint16_t)c, col});
}

void SceneBuilder::quad(int mesh, int a, int b, int c, int d, Color col)
{
    tri(mesh, a, b, c, col);
    tri(mesh, a, c, d, col);
}

int SceneBuilder::object(const char *name, int mesh, Vec3 pos, Quat rot, Vec3 scale, uint16_t flags, uint32_t tag_mask)
{
    ObjB o;
    if (name) o.name = name;
    o.mesh = mesh;
    o.pos = pos;
    o.rot = rot;
    o.scale = scale;
    o.flags = flags;
    o.tags = tag_mask;
    objects.push_back(o);
    return (int)objects.size() - 1;
}

uint32_t SceneBuilder::tag(const char *name)
{
    for (size_t i = 0; i < tags.size(); ++i)
        if (tags[i] == name) return 1u << i;
    if (tags.size() >= 32) return 0;
    tags.push_back(name);
    return 1u << (tags.size() - 1);
}

// ---------------------------------------------------------------------------------------------
// primitives
// ---------------------------------------------------------------------------------------------
int SceneBuilder::box6(const char *name, Vec3 s, const Color c[6])
{
    int m = add_mesh(name);
    float hx = s.x * 0.5f, hy = s.y * 0.5f, hz = s.z * 0.5f;
    for (int i = 0; i < 8; ++i) vert(m, Vec3{(i & 1) ? hx : -hx, (i & 2) ? hy : -hy, (i & 4) ? hz : -hz});
    quad(m, 5, 1, 3, 7, c[0]);   // +X
    quad(m, 0, 4, 6, 2, c[1]);   // -X
    quad(m, 2, 6, 7, 3, c[2]);   // +Y
    quad(m, 0, 1, 5, 4, c[3]);   // -Y
    quad(m, 4, 5, 7, 6, c[4]);   // +Z
    quad(m, 0, 2, 3, 1, c[5]);   // -Z
    return m;
}

int SceneBuilder::box(const char *name, Vec3 s, Color c)
{
    const Color cc[6] = {c, c, c, c, c, c};
    return box6(name, s, cc);
}

int SceneBuilder::pyramid(const char *name, float base, float height, Color c)
{
    int m = add_mesh(name);
    float h = base * 0.5f;
    vert(m, Vec3{-h, 0, h});
    vert(m, Vec3{h, 0, h});
    vert(m, Vec3{h, 0, -h});
    vert(m, Vec3{-h, 0, -h});
    vert(m, Vec3{0, height, 0});
    for (int i = 0; i < 4; ++i) tri(m, i, (i + 1) & 3, 4, c);
    quad(m, 0, 3, 2, 1, c);
    return m;
}

int SceneBuilder::prism_roof(const char *name, Vec3 s, Color roof, Color gable)
{
    int m = add_mesh(name);
    float x = s.x * 0.5f, z = s.z * 0.5f, H = s.y;
    vert(m, Vec3{-x, 0, -z});
    vert(m, Vec3{x, 0, -z});
    vert(m, Vec3{x, 0, z});
    vert(m, Vec3{-x, 0, z});
    vert(m, Vec3{-x, H, 0});
    vert(m, Vec3{x, H, 0});
    quad(m, 3, 2, 5, 4, roof);
    quad(m, 1, 0, 4, 5, roof);
    tri(m, 2, 1, 5, gable);
    tri(m, 0, 3, 4, gable);
    return m;
}

int SceneBuilder::cylinder(const char *name, float r, float h, int seg, Color side, Color cap)
{
    if (seg < 3) seg = 3;
    int m = add_mesh(name);
    for (int i = 0; i < seg; ++i) {
        float a = 6.2831853f * i / seg;
        vert(m, Vec3{r * cosf(a), 0, r * sinf(a)});
        vert(m, Vec3{r * cosf(a), h, r * sinf(a)});
    }
    for (int i = 0; i < seg; ++i) {
        int j = (i + 1) % seg;
        quad(m, 2 * j, 2 * i, 2 * i + 1, 2 * j + 1, side);
    }
    for (int i = 1; i + 1 < seg; ++i) {
        tri(m, 1, 2 * (i + 1) + 1, 2 * i + 1, cap);   // top
        tri(m, 0, 2 * i, 2 * (i + 1), cap);           // bottom
    }
    return m;
}

int SceneBuilder::cone(const char *name, float r, float h, int seg, Color side, Color base)
{
    if (seg < 3) seg = 3;
    int m = add_mesh(name);
    for (int i = 0; i < seg; ++i) {
        float a = 6.2831853f * i / seg;
        vert(m, Vec3{r * cosf(a), 0, r * sinf(a)});
    }
    int apex = vert(m, Vec3{0, h, 0});
    for (int i = 0; i < seg; ++i) tri(m, (i + 1) % seg, i, apex, side);
    for (int i = 1; i + 1 < seg; ++i) tri(m, 0, i, i + 1, base);
    return m;
}

int SceneBuilder::ico(const char *name, float r, int subdiv, Color c, float jitter, uint32_t seed)
{
    const float t = 1.6180339f;
    std::vector<Vec3> v = {{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
                           {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
    struct F {
        int a, b, c;
    };
    std::vector<F> f = {{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4},
                        {11, 10, 2}, {10, 7, 6}, {7, 1, 8}, {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8},
                        {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
    for (auto &p : v) p = normalize(p);
    for (int s = 0; s < subdiv && s < 4; ++s) {
        std::map<uint32_t, int> mid;
        auto midpoint = [&](int a, int b) {
            uint32_t key = a < b ? ((uint32_t)a << 16 | (uint32_t)b) : ((uint32_t)b << 16 | (uint32_t)a);
            auto it = mid.find(key);
            if (it != mid.end()) return it->second;
            v.push_back(normalize((v[a] + v[b]) * 0.5f));
            mid[key] = (int)v.size() - 1;
            return (int)v.size() - 1;
        };
        std::vector<F> nf;
        for (const F &q : f) {
            int ab = midpoint(q.a, q.b), bc = midpoint(q.b, q.c), ca = midpoint(q.c, q.a);
            nf.push_back({q.a, ab, ca});
            nf.push_back({q.b, bc, ab});
            nf.push_back({q.c, ca, bc});
            nf.push_back({ab, bc, ca});
        }
        f.swap(nf);
    }
    g_seed = seed;
    int m = add_mesh(name);
    for (auto &p : v) vert(m, p * (r * (1.0f + jitter * (frand() * 2 - 1))));
    const std::vector<Vec3> &mv = meshes[m].v;
    for (const F &q : f) {
        Vec3 n = cross(mv[q.b] - mv[q.a], mv[q.c] - mv[q.a]);
        if (dot(n, mv[q.a] + mv[q.b] + mv[q.c]) >= 0) tri(m, q.a, q.b, q.c, c);
        else tri(m, q.a, q.c, q.b, c);
    }
    return m;
}

int SceneBuilder::grid(const char *name, int nx, int nz, float cell, float (*height)(float, float, void *),
                       Color (*colour)(float, float, float, void *), void *user)
{
    int m = add_mesh(name);
    float x0 = -nx * cell * 0.5f, z0 = -nz * cell * 0.5f;
    for (int j = 0; j <= nz; ++j)
        for (int i = 0; i <= nx; ++i) {
            float x = x0 + i * cell, z = z0 + j * cell;
            vert(m, Vec3{x, height ? height(x, z, user) : 0.f, z});
        }
    const std::vector<Vec3> &v = meshes[m].v;
    auto col = [&](int a, int b, int c) {
        Vec3 g = (v[a] + v[b] + v[c]) * (1.0f / 3);
        return colour ? colour(g.x, g.z, g.y, user) : (Color)0x7BEF;
    };
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i) {
            int a = j * (nx + 1) + i, b = a + 1, d = a + nx + 1, c = d + 1;
            if ((i + j) & 1) {
                tri(m, a, d, b, col(a, d, b));
                tri(m, b, d, c, col(b, d, c));
            } else {
                tri(m, a, d, c, col(a, d, c));
                tri(m, a, c, b, col(a, c, b));
            }
        }
    return m;
}

// ---------------------------------------------------------------------------------------------
// writer
// ---------------------------------------------------------------------------------------------
const char *SceneBuilder::validate() const
{
    if (meshes.size() > 1024) return "too many meshes";
    if (objects.size() > 4096) return "too many objects";
    if (tags.size() > 32) return "too many tags";
    size_t nv = 0, nt = 0;
    for (const MeshB &m : meshes) {
        if (m.v.empty() || m.t.empty()) return "empty mesh";
        if (m.v.size() > 65535 || m.t.size() > 65535) return "mesh too large (65535 vertices/triangles)";
        for (const Tri &t : m.t)
            if (t.a >= m.v.size() || t.b >= m.v.size() || t.c >= m.v.size()) return "index out of range";
        if (m.name.size() > 63) return "name too long";
        nv += m.v.size();
        nt += m.t.size();
    }
    if (nv > 262144 || nt > 262144) return "scene too large";
    for (const ObjB &o : objects) {
        if (o.mesh >= (int)meshes.size() || o.mesh < -1) return "object mesh out of range";
        if (o.flags & ~OBJ_FILE_MASK) return "object flags";
        if (o.name.size() > 63) return "name too long";
        if (tags.size() < 32 && (o.tags >> tags.size())) return "object uses an undefined tag";
    }
    for (const std::string &t : tags)
        if (t.empty() || t.size() > 63) return "bad tag name";
    if (env.fog && !(env.fog_start < env.fog_end)) return "fog_start >= fog_end";
    if (!(camera.near_z > 0 && camera.far_z > camera.near_z && camera.fov_y >= 10 && camera.fov_y <= 160)) return "camera";
    return nullptr;
}

std::vector<uint8_t> SceneBuilder::write() const
{
    std::vector<uint8_t> b;
    if (validate()) return b;
    // string pool (deduplicated)
    std::vector<uint8_t> pool;
    std::map<std::string, uint16_t> at;
    bool overflow = false;
    auto str = [&](const std::string &s) -> uint16_t {
        if (s.empty()) return kNone;
        auto it = at.find(s);
        if (it != at.end()) return it->second;
        if (pool.size() + s.size() + 1 >= 0xFFFF) {
            overflow = true;
            return kNone;
        }
        uint16_t off = (uint16_t)pool.size();
        pool.insert(pool.end(), s.begin(), s.end());
        pool.push_back(0);
        at[s] = off;
        return off;
    };
    std::vector<uint16_t> mesh_names, obj_names, tag_names;
    for (const MeshB &m : meshes) mesh_names.push_back(str(m.name));
    for (const ObjB &o : objects) obj_names.push_back(str(o.name));
    for (const std::string &t : tags) tag_names.push_back(str(t));
    if (overflow) return b;
    uint32_t nv = 0, nt = 0;
    for (const MeshB &m : meshes) {
        nv += (uint32_t)m.v.size();
        nt += (uint32_t)m.t.size();
    }

    Out o{b};
    b.insert(b.end(), {'J', 'X', '3', 'D'});
    o.u16(1);
    o.u16(32);
    o.u32(0);   // file_bytes (patched)
    o.u32(0);   // crc (patched)
    o.u16((uint16_t)meshes.size());
    o.u16((uint16_t)objects.size());
    o.u32(nv);
    o.u32(nt);
    o.u16((uint16_t)pool.size());
    o.u16((uint16_t)tags.size());
    if (!pool.empty()) {
        size_t c = o.begin_chunk("STRS");
        b.insert(b.end(), pool.begin(), pool.end());
        o.end_chunk(c);
    }
    if (!tags.empty()) {
        size_t c = o.begin_chunk("TAGS");
        for (uint16_t n : tag_names) o.u16(n);
        o.end_chunk(c);
    }
    {
        size_t c = o.begin_chunk("ENVR");
        o.u32(env.sky & 0xFFFFFF);
        o.u32(env.ambient & 0xFFFFFF);
        o.u32(env.light & 0xFFFFFF);
        o.f32(env.light_dir.x);
        o.f32(env.light_dir.y);
        o.f32(env.light_dir.z);
        o.u32(env.fog ? 1 : 0);
        o.f32(env.fog_start);
        o.f32(env.fog_end);
        o.u32(0);
        o.end_chunk(c);
    }
    {
        size_t c = o.begin_chunk("CAMR");
        const Camera &k = camera;
        o.f32(k.pos.x);
        o.f32(k.pos.y);
        o.f32(k.pos.z);
        o.f32(k.rot.x);
        o.f32(k.rot.y);
        o.f32(k.rot.z);
        o.f32(k.rot.w);
        o.f32(k.fov_y);
        o.f32(k.near_z);
        o.f32(k.far_z);
        o.end_chunk(c);
    }
    for (size_t i = 0; i < meshes.size(); ++i) {
        const MeshB &m = meshes[i];
        size_t c = o.begin_chunk("MESH");
        o.u16((uint16_t)m.v.size());
        o.u16((uint16_t)m.t.size());
        o.u16(mesh_names[i]);
        o.u16(0);
        for (const Vec3 &p : m.v) {
            o.f32(p.x);
            o.f32(p.y);
            o.f32(p.z);
        }
        for (const Tri &t : m.t) {
            o.u16(t.a);
            o.u16(t.b);
            o.u16(t.c);
            o.u16(t.color);
        }
        o.end_chunk(c);
    }
    if (!objects.empty()) {
        size_t c = o.begin_chunk("OBJS");
        for (size_t i = 0; i < objects.size(); ++i) {
            const ObjB &ob = objects[i];
            o.u16(ob.mesh < 0 ? kNone : (uint16_t)ob.mesh);
            o.u16(ob.flags);
            o.u32(ob.tags);
            o.f32(ob.pos.x);
            o.f32(ob.pos.y);
            o.f32(ob.pos.z);
            o.f32(ob.rot.x);
            o.f32(ob.rot.y);
            o.f32(ob.rot.z);
            o.f32(ob.rot.w);
            o.f32(ob.scale.x);
            o.f32(ob.scale.y);
            o.f32(ob.scale.z);
            o.u16(obj_names[i]);
            o.u16(0);
        }
        o.end_chunk(c);
    }
    o.put_u32(8, (uint32_t)b.size());
    o.put_u32(12, crc32_of(b.data() + 32, b.size() - 32));
    return b;
}

bool SceneBuilder::save(const char *path) const
{
    std::vector<uint8_t> b = write();
    if (b.empty()) return false;
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(b.data(), 1, b.size(), f) == b.size();
    return fclose(f) == 0 && ok;
}

// ---------------------------------------------------------------------------------------------
// the bench scene
// ---------------------------------------------------------------------------------------------
namespace {
float bench_height(float x, float z, void *)
{
    return 0.9f * sinf(x * 0.28f) * cosf(z * 0.23f) + 0.5f * sinf(x * 0.11f + z * 0.17f + 1.3f);
}
Color bench_colour(float x, float z, float y, void *)
{
    uint32_t h = (uint32_t)((int)(x * 7.1f) * 73856093) ^ (uint32_t)((int)(z * 5.3f) * 19349663);
    int jitter = (int)(h >> 28) - 8;   // -8..7
    int g = 150 + (int)(y * 40) + jitter * 2, r = 70 + (int)(y * 25) + jitter, bl = 50 + jitter;
    auto c8 = [](int v) { return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v)); };
    return rgb(c8(r), c8(g), c8(bl));
}
}  // namespace

void build_bench_scene(SceneBuilder &b)
{
    b.env = Env{};
    b.env.fog_start = 14;
    b.env.fog_end = 34;
    b.camera.pos = Vec3{0, 7.5f, 15};
    b.camera.rot = quat_euler(0, -0.42f, 0);
    b.camera.fov_y = 60;
    b.camera.near_z = 0.2f;
    b.camera.far_z = 40;
    const float cell = 1.8f;
    const int n = 14;
    int ground = b.grid("ground", n, n, cell, bench_height, bench_colour, nullptr);
    b.object("ground", ground, Vec3{0, 0, 0});
    const Color walls[6] = {hex(0xE8D8B0), hex(0xD8C8A0), hex(0xF0E0C0), hex(0x806040), hex(0xE0D0A8), hex(0xC8B890)};
    int house = b.box6("house", Vec3{2.2f, 1.6f, 1.8f}, walls);
    int roof = b.prism_roof("roof", Vec3{2.5f, 1.0f, 2.1f}, hex(0xB0442C), hex(0xD8C8A0));
    int trunk = b.cylinder("trunk", 0.18f, 0.9f, 6, hex(0x6B4A2B), hex(0x5A3A20));
    int crown = b.cone("crown", 0.85f, 2.0f, 9, hex(0x2E7D32), hex(0x1B5E20));
    int rock = b.ico("rock", 0.6f, 1, hex(0x8A8A8A), 0.25f, 7);
    uint32_t t_house = b.tag("house"), t_tree = b.tag("tree");
    const float hp[][3] = {{-5, 0, -4}, {3.5f, 0, -6}, {-1, 0, 2}, {6, 0, 1.5f}, {-7, 0, 4}, {1.5f, 0, -11}};
    for (int i = 0; i < 6; ++i) {
        float x = hp[i][0], z = hp[i][2], y = bench_height(x, z, nullptr);
        Quat q = quat_euler(hp[i][1] + 0.5f * i, 0, 0);
        b.object("house", house, Vec3{x, y + 0.8f, z}, q, Vec3{1, 1, 1}, 0, t_house);
        b.object("roof", roof, Vec3{x, y + 1.6f, z}, q, Vec3{1, 1, 1}, 0, t_house);
    }
    g_seed = 1234;
    for (int i = 0; i < 12; ++i) {
        float x = -11 + frand() * 22, z = -11 + frand() * 18, y = bench_height(x, z, nullptr);
        float s = 0.8f + frand() * 0.5f;
        b.object("trunk", trunk, Vec3{x, y - 0.1f, z}, Quat{}, Vec3{s, s, s}, 0, t_tree);
        b.object("crown", crown, Vec3{x, y + 0.7f * s, z}, quat_euler(frand() * 6, 0, 0), Vec3{s, s, s}, 0, t_tree);
    }
    for (int i = 0; i < 4; ++i) {
        float x = -8 + i * 5.3f, z = 5 - i * 3.1f;
        b.object("rock", rock, Vec3{x, bench_height(x, z, nullptr), z}, quat_euler(i * 1.7f, 0.3f, 0));
    }
}

}  // namespace jx::g3d
