// jx_3d scene: one allocation per scene, .j3d loader (streamed, strict bounds checks, CRC).
#include <stdio.h>
#include <new>
#include <stdlib.h>
#include <string.h>

#include "jx_3d.h"

namespace jx::g3d {

namespace {

constexpr uint32_t kMaxMeshes = 1024, kMaxObjects = 4096, kMaxVerts = 262144, kMaxTris = 262144, kMaxTags = 32;
constexpr uint32_t kMaxName = 63;

uint32_t crc_update(uint32_t crc, const uint8_t *p, size_t n)
{
    static const uint32_t T[16] = {0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4,
                                   0x4DB26158, 0x5005713C, 0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C,
                                   0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ T[crc & 15];
        crc = (crc >> 4) ^ T[crc & 15];
    }
    return ~crc;
}

inline uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
inline float rdf(const uint8_t *p)
{
    uint32_t u = rd32(p);
    float f;
    memcpy(&f, &u, 4);
    return f;
}
inline bool finite3(Vec3 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }
inline size_t align4(size_t n) { return (n + 3) & ~(size_t)3; }
inline size_t align8(size_t n) { return (n + 7) & ~(size_t)7; }

}  // namespace

// Byte source: memory or FILE*, with a running CRC over everything after the header.
struct Src {
    const uint8_t *mem = nullptr;
    FILE *f = nullptr;
    uint32_t size = 0, pos = 0, crc = 0;
    bool crc_on = false;
    bool read(void *dst, uint32_t n)
    {
        if (n > size - pos) return false;
        if (mem) memcpy(dst, mem + pos, n);
        else if (fread(dst, 1, n, f) != n) return false;
        if (crc_on) crc = crc_update(crc, (const uint8_t *)dst, n);
        pos += n;
        return true;
    }
    bool skip(uint32_t n)
    {
        uint8_t tmp[64];
        while (n) {
            uint32_t k = n < sizeof tmp ? n : (uint32_t)sizeof tmp;
            if (!read(tmp, k)) return false;
            n -= k;
        }
        return true;
    }
};

struct Loader {
    Scene &s;
    Src &src;
    const LoadOptions &opt;
    uint32_t nverts = 0, ntris = 0, used_v = 0, used_t = 0, nstr = 0;
    int meshes_seen = 0;
    bool seen_strs = false, seen_tags = false, seen_envr = false, seen_camr = false, seen_objs = false;
    Vec3 *verts = nullptr;
    Tri *tris = nullptr;
    uint16_t *tags = nullptr;
    char *strs = nullptr;

    const char *run();
    const char *chunk_mesh(uint32_t bytes);
    const char *chunk_objs(uint32_t bytes);
    bool name_ok(uint16_t off) const
    {
        if (off == kNone) return true;
        if (off >= nstr) return false;
        size_t n = strnlen(strs + off, nstr - off);
        return n >= 1 && n <= kMaxName && off + n < nstr;
    }
};

const char *Loader::run()
{
    const uint16_t one = 1;
    if (*(const uint8_t *)&one != 1) return "big-endian host not supported";
    uint8_t h[32];
    if (src.size < 32 || !src.read(h, 32)) return "file too short";
    if (memcmp(h, "JX3D", 4) != 0) return "not a .j3d file (magic)";
    if (rd16(h + 4) != 1) return "unsupported .j3d version";
    uint32_t hb = rd16(h + 6), fb = rd32(h + 8), crc = rd32(h + 12);
    if (hb < 32 || (hb & 3)) return "bad header size";
    if (fb != src.size) return "file size mismatch (truncated?)";
    if (hb > fb) return "bad header size";
    uint32_t nmesh = rd16(h + 16), nobj = rd16(h + 18);
    nverts = rd32(h + 20);
    ntris = rd32(h + 24);
    nstr = rd16(h + 28);
    uint32_t ntag = rd16(h + 30);
    if (nmesh > kMaxMeshes || nobj > kMaxObjects || nverts > kMaxVerts || ntris > kMaxTris || ntag > kMaxTags)
        return "scene too large";
    if (nverts < nmesh || ntris < nmesh) return "bad vertex/triangle totals";
    // fixed payload sizes give a cheap upper bound: a lying header can't make us allocate more than the file holds
    if ((uint64_t)nverts * 12 + (uint64_t)ntris * 8 + (uint64_t)nobj * 52 + nstr + ntag * 2 > fb) return "header counts exceed the file";
    if (!src.skip(hb - 32)) return "file too short";
    src.crc_on = opt.check_crc;

    // one block: meshes | verts | objects | tris | tags | strings
    uint32_t cap = nobj + opt.extra_objects;
    if (cap > 65535) return "too many objects";
    size_t o_mesh = 0, o_v = align8(o_mesh + nmesh * sizeof(Mesh)), o_obj = align8(o_v + nverts * sizeof(Vec3));
    size_t o_tri = align8(o_obj + cap * sizeof(Object)), o_tag = align8(o_tri + ntris * sizeof(Tri));
    size_t o_str = align8(o_tag + ntag * 2), total = align8(o_str + nstr + 1);
    s.alloc_ = opt.alloc;
    uint8_t *blk = (uint8_t *)(opt.alloc.alloc ? opt.alloc.alloc(opt.alloc.ud, total) : malloc(total));
    if (!blk) return "out of memory";
    memset(blk, 0, total);
    s.block_ = blk;
    s.block_bytes_ = total;
    s.meshes_ = (Mesh *)(blk + o_mesh);
    for (uint32_t i = 0; i < nmesh; ++i) new (&s.meshes_[i]) Mesh();
    verts = (Vec3 *)(blk + o_v);
    s.objs_ = (Object *)(blk + o_obj);
    for (uint32_t i = 0; i < cap; ++i) {
        new (&s.objs_[i]) Object();
        if (i >= nobj) s.objs_[i].flags = OBJ_FREE;
    }
    tris = (Tri *)(blk + o_tri);
    tags = (uint16_t *)(blk + o_tag);
    strs = (char *)(blk + o_str);
    s.nmesh_ = (int)nmesh;
    s.nobj_ = (int)nobj;
    s.obj_cap_ = (int)cap;
    s.ntags_ = (int)ntag;
    s.nstr_ = nstr;
    s.strs_ = strs;
    s.tags_ = tags;
    s.camera = Camera{};
    s.env = Env{};

    // chunks
    while (src.pos < src.size) {
        uint8_t ch[8];
        if (!src.read(ch, 8)) return "truncated chunk header";
        uint32_t bytes = rd32(ch + 4);
        uint32_t padded = (bytes + 3) & ~3u;
        if (bytes > src.size - src.pos || padded > src.size - src.pos) return "chunk runs past the end";
        uint32_t end = src.pos + padded;
        const char *e = nullptr;
        if (!memcmp(ch, "MESH", 4)) {
            e = chunk_mesh(bytes);
        } else if (!memcmp(ch, "OBJS", 4)) {
            e = chunk_objs(bytes);
        } else if (!memcmp(ch, "STRS", 4)) {
            if (seen_strs) return "duplicate STRS";
            seen_strs = true;
            if (bytes != nstr || nstr == 0) return "STRS size mismatch";
            if (!src.read(strs, nstr)) return "truncated STRS";
            if (strs[nstr - 1] != 0) return "STRS not 0-terminated";
        } else if (!memcmp(ch, "TAGS", 4)) {
            if (seen_tags) return "duplicate TAGS";
            seen_tags = true;
            if (bytes != ntag * 2 || ntag == 0) return "TAGS size mismatch";
            uint8_t b[2];
            for (uint32_t i = 0; i < ntag; ++i) {
                if (!src.read(b, 2)) return "truncated TAGS";
                tags[i] = rd16(b);
            }
        } else if (!memcmp(ch, "ENVR", 4)) {
            if (seen_envr) return "duplicate ENVR";
            seen_envr = true;
            uint8_t b[40];
            if (bytes != 40 || !src.read(b, 40)) return "bad ENVR";
            Env &v = s.env;
            v.sky = rd32(b);
            v.ambient = rd32(b + 4);
            v.light = rd32(b + 8);
            v.light_dir = Vec3{rdf(b + 12), rdf(b + 16), rdf(b + 20)};
            uint32_t fl = rd32(b + 24);
            v.fog_start = rdf(b + 28);
            v.fog_end = rdf(b + 32);
            if ((v.sky | v.ambient | v.light) >> 24) return "ENVR colour out of range";
            if (fl & ~1u) return "ENVR unknown flags";
            if (rd32(b + 36) != 0) return "ENVR reserved not 0";
            v.fog = fl & 1;
            if (!finite3(v.light_dir) || !isfinite(v.fog_start) || !isfinite(v.fog_end)) return "ENVR not finite";
            if (v.fog && !(v.fog_start < v.fog_end)) return "ENVR fog_start >= fog_end";
            v.light_dir = normalize(v.light_dir);
        } else if (!memcmp(ch, "CAMR", 4)) {
            if (seen_camr) return "duplicate CAMR";
            seen_camr = true;
            uint8_t b[40];
            if (bytes != 40 || !src.read(b, 40)) return "bad CAMR";
            Camera &c = s.camera;
            c.pos = Vec3{rdf(b), rdf(b + 4), rdf(b + 8)};
            c.rot = Quat{rdf(b + 12), rdf(b + 16), rdf(b + 20), rdf(b + 24)};
            c.fov_y = rdf(b + 28);
            c.near_z = rdf(b + 32);
            c.far_z = rdf(b + 36);
            if (!finite3(c.pos) || !isfinite(c.rot.x) || !isfinite(c.rot.y) || !isfinite(c.rot.z) || !isfinite(c.rot.w))
                return "CAMR not finite";
            float ql = c.rot.x * c.rot.x + c.rot.y * c.rot.y + c.rot.z * c.rot.z + c.rot.w * c.rot.w;
            if (!(ql > 1e-6f) || !(ql < 1e12f)) return "CAMR rotation is zero";
            c.rot = normalize(c.rot);
            if (!(c.fov_y >= 10 && c.fov_y <= 160)) return "CAMR fov out of range";
            if (!(c.near_z > 0) || !(c.far_z > c.near_z) || !(c.far_z <= c.near_z * 100000.f)) return "CAMR near/far invalid";
        } else {
            if (!src.skip(bytes)) return "truncated chunk";
        }
        if (e) return e;
        if (src.pos > end) return "chunk overrun";
        if (!src.skip(end - src.pos)) return "truncated chunk padding";
    }
    if (src.pos != src.size) return "trailing bytes";
    if (meshes_seen != (int)nmesh) return "MESH count mismatch";
    if (used_v != nverts || used_t != ntris) return "vertex/triangle totals mismatch";
    if (nobj && !seen_objs) return "OBJS missing";
    if (nstr && !seen_strs) return "STRS missing";
    if (ntag && !seen_tags) return "TAGS missing";
    if (opt.check_crc && src.crc != crc) return "CRC mismatch (corrupt file)";

    // cross-references (strings may come after their users)
    for (uint32_t i = 0; i < nmesh; ++i)
        if (!name_ok(s.meshes_[i].name)) return "bad mesh name";
    for (uint32_t i = 0; i < ntag; ++i)
        if (tags[i] == kNone || !name_ok(tags[i])) return "bad tag name";
    for (uint32_t i = 0; i < nobj; ++i) {
        const Object &o = s.objs_[i];
        if (!name_ok(o.name)) return "bad object name";
        if (o.mesh != kNone && o.mesh >= nmesh) return "object mesh index out of range";
        if (ntag < 32 && (o.tags >> ntag)) return "object uses an undefined tag";
    }
    return nullptr;
}

const char *Loader::chunk_mesh(uint32_t bytes)
{
    if (meshes_seen >= s.nmesh_) return "too many MESH chunks";
    uint8_t b[8];
    if (bytes < 8 || !src.read(b, 8)) return "bad MESH";
    uint32_t nv = rd16(b), nt = rd16(b + 2);
    uint16_t name = rd16(b + 4), flags = rd16(b + 6);
    if (nv == 0 || nt == 0) return "empty MESH";
    if (flags) return "MESH unknown flags";
    if (bytes != 8 + nv * 12 + nt * 8) return "MESH size mismatch";
    if (nv > nverts - used_v || nt > ntris - used_t) return "MESH exceeds header totals";
    Vec3 *v = verts + used_v;
    Tri *t = tris + used_t;
    if (!src.read(v, nv * 12) || !src.read(t, nt * 8)) return "truncated MESH";
    Vec3 lo = v[0], hi = v[0];
    for (uint32_t i = 0; i < nv; ++i) {
        if (!finite3(v[i]) || fabsf(v[i].x) > 1e6f || fabsf(v[i].y) > 1e6f || fabsf(v[i].z) > 1e6f)
            return "MESH vertex not finite / too large";
        lo = Vec3{fminf(lo.x, v[i].x), fminf(lo.y, v[i].y), fminf(lo.z, v[i].z)};
        hi = Vec3{fmaxf(hi.x, v[i].x), fmaxf(hi.y, v[i].y), fmaxf(hi.z, v[i].z)};
    }
    for (uint32_t i = 0; i < nt; ++i)
        if (t[i].a >= nv || t[i].b >= nv || t[i].c >= nv) return "MESH index out of range";
    Mesh &m = s.meshes_[meshes_seen++];
    m.v = v;
    m.t = t;
    m.nv = (uint16_t)nv;
    m.nt = (uint16_t)nt;
    m.name = name;
    m.flags = 0;
    m.center = (lo + hi) * 0.5f;
    float r2 = 0;
    for (uint32_t i = 0; i < nv; ++i) {
        Vec3 d = v[i] - m.center;
        r2 = fmaxf(r2, dot(d, d));
    }
    m.radius = sqrtf(r2) * 1.0001f + 1e-6f;
    if ((int)nv > s.max_nv_) s.max_nv_ = (int)nv;
    used_v += nv;
    used_t += nt;
    return nullptr;
}

const char *Loader::chunk_objs(uint32_t bytes)
{
    if (seen_objs) return "duplicate OBJS";
    seen_objs = true;
    if (bytes != (uint32_t)s.nobj_ * 52) return "OBJS size mismatch";
    for (int i = 0; i < s.nobj_; ++i) {
        uint8_t b[52];
        if (!src.read(b, 52)) return "truncated OBJS";
        Object &o = s.objs_[i];
        o.mesh = rd16(b);
        o.flags = rd16(b + 2);
        o.tags = rd32(b + 4);
        o.pos = Vec3{rdf(b + 8), rdf(b + 12), rdf(b + 16)};
        o.rot = Quat{rdf(b + 20), rdf(b + 24), rdf(b + 28), rdf(b + 32)};
        o.scale = Vec3{rdf(b + 36), rdf(b + 40), rdf(b + 44)};
        o.name = rd16(b + 48);
        if (rd16(b + 50) != 0) return "OBJS reserved not 0";
        if (o.flags & ~OBJ_FILE_MASK) return "OBJS unknown flags";
        if (!finite3(o.pos) || !finite3(o.scale) || !isfinite(o.rot.x) || !isfinite(o.rot.y) || !isfinite(o.rot.z) ||
            !isfinite(o.rot.w))
            return "OBJS not finite";
        float ql = o.rot.x * o.rot.x + o.rot.y * o.rot.y + o.rot.z * o.rot.z + o.rot.w * o.rot.w;
        if (!(ql > 1e-6f) || !(ql < 1e12f)) return "OBJS rotation is zero";
        o.rot = normalize(o.rot);
    }
    return nullptr;
}

// ---------------------------------------------------------------------------------------------

void Scene::clear()
{
    if (block_) {
        if (alloc_.release) alloc_.release(alloc_.ud, block_);
        else free(block_);
    }
    alloc_ = Allocator{};
    block_ = nullptr;
    block_bytes_ = 0;
    meshes_ = nullptr;
    objs_ = nullptr;
    strs_ = nullptr;
    tags_ = nullptr;
    nmesh_ = nobj_ = obj_cap_ = ntags_ = max_nv_ = 0;
    nstr_ = 0;
}

static const char *load_common(Scene &s, Src &src, const LoadOptions &o, uint32_t &err_off)
{
    Loader L{s, src, o};
    const char *e = L.run();
    err_off = e ? src.pos : 0;
    return e;
}

const char *Scene::load_memory(const void *data, size_t bytes, const LoadOptions &o)
{
    clear();
    if (!data || bytes > 0x7FFFFFFF) return "no data";
    Src src;
    src.mem = (const uint8_t *)data;
    src.size = (uint32_t)bytes;
    const char *e = load_common(*this, src, o, err_off_);
    if (e) clear();
    return e;
}

const char *Scene::load_stream(FILE *f, const LoadOptions &o)
{
    clear();
    if (!f) return "cannot open file";
    long start = ftell(f), n = -1;
    if (start >= 0 && fseek(f, 0, SEEK_END) == 0) n = ftell(f);
    if (n < 0 || n - start > 0x7FFFFFFF || fseek(f, start, SEEK_SET) != 0) return "cannot read file";
    Src src;
    src.f = f;
    src.size = (uint32_t)(n - start);
    const char *e = load_common(*this, src, o, err_off_);
    if (e) clear();
    return e;
}

const char *Scene::load_file(const char *path, const LoadOptions &o)
{
    clear();
    FILE *f = fopen(path, "rb");
    if (!f) return "cannot open file";
    const char *e = load_stream(f, o);
    fclose(f);
    return e;
}

const char *Scene::name(uint16_t off) const
{
    if (off == kNone || off >= nstr_ || !strs_) return "";
    return strs_ + off;
}

int Scene::find_object(const char *nm) const
{
    for (int i = 0; i < nobj_; ++i)
        if (!(objs_[i].flags & OBJ_FREE) && objs_[i].name != kNone && strcmp(strs_ + objs_[i].name, nm) == 0) return i;
    return -1;
}

const char *Scene::tag_name(int bit) const { return (bit >= 0 && bit < ntags_) ? name(tags_[bit]) : ""; }

uint32_t Scene::tag_mask(const char *tag) const
{
    for (int i = 0; i < ntags_; ++i)
        if (strcmp(name(tags_[i]), tag) == 0) return 1u << i;
    return 0;
}

int Scene::spawn(uint16_t mesh, Vec3 pos, Quat rot, Vec3 scale, uint16_t flags)
{
    if (mesh != kNone && mesh >= nmesh_) return -1;
    int slot = -1;
    for (int i = 0; i < nobj_; ++i)
        if (objs_[i].flags & OBJ_FREE) {
            slot = i;
            break;
        }
    if (slot < 0) {
        if (nobj_ >= obj_cap_) return -1;
        slot = nobj_++;
    }
    Object &o = objs_[slot];
    o = Object{};
    o.mesh = mesh;
    o.pos = pos;
    o.rot = rot;
    o.scale = scale;
    o.flags = (uint16_t)(flags & ~OBJ_FREE);
    return slot;
}

void Scene::despawn(int i)
{
    if (i < 0 || i >= nobj_) return;
    objs_[i] = Object{};
    objs_[i].flags = OBJ_FREE;
    while (nobj_ > 0 && (objs_[nobj_ - 1].flags & OBJ_FREE)) {
        // keep file objects' indices stable: only trim free slots at the end
        --nobj_;
    }
}

uint32_t Scene::total_object_tris() const
{
    uint32_t n = 0;
    for (int i = 0; i < nobj_; ++i)
        if (!(objs_[i].flags & OBJ_FREE) && objs_[i].mesh != kNone) n += meshes_[objs_[i].mesh].nt;
    return n;
}

uint32_t Scene::total_object_verts() const
{
    uint32_t n = 0;
    for (int i = 0; i < nobj_; ++i)
        if (!(objs_[i].flags & OBJ_FREE) && objs_[i].mesh != kNone) n += meshes_[objs_[i].mesh].nv;
    return n;
}

}  // namespace jx::g3d
