// JANUS 3D: a small low-poly engine (flat shading, per-face colours) that renders into a jx::Canvas.
// Pure C++17, no ESP-IDF dependency (the optional "g3d" console bench is the only device-only file).
//
// ================================================================================================
// Conventions
// ================================================================================================
// * Right-handed world, +Y up. Units are free (metres suggested: the default fog/far suit that).
// * Object transform: world = pos + rot * (scale * local)   (scale per axis, then rotation, then translation).
// * A camera looks along its local -Z with local +Y up (OpenGL / glTF / Godot convention).
// * Triangles are FRONT-facing when their vertices a,b,c run COUNTER-CLOCKWISE seen from the front (outside).
//   Back faces are culled unless the object has OBJ_TWO_SIDED. A negative scale (mirror) is handled.
// * Euler helpers take radians: yaw about +Y, then pitch about +X, then roll about +Z (q = yaw * pitch * roll).
//   yaw 0 / pitch 0 looks along -Z; positive yaw turns left (towards -X); positive pitch looks up.
// * light_dir is the direction the light TRAVELS (e.g. (0,-1,0) = straight down from above).
// * Colours: per-face RGB565 (jx::Color, native order); environment colours are 0x00RRGGBB.
//
// ================================================================================================
// .j3d scene file, version 1 (all little-endian; f32 = IEEE-754 binary32; u16/u32 unsigned)
// ================================================================================================
// Header, 32 bytes:
//    0  u8[4] magic        "JX3D"
//    4  u16   version      1
//    6  u16   header_bytes 32 (offset of the first chunk; >= 32, multiple of 4; extra bytes are ignored)
//    8  u32   file_bytes   size of the whole file
//   12  u32   crc32        CRC-32 (IEEE, same as zlib crc32()) of bytes [header_bytes, file_bytes)
//   16  u16   mesh_count   <= 1024            (number of MESH chunks)
//   18  u16   object_count <= 4096
//   20  u32   vertex_count sum of the MESH vertex counts  (<= 262144)
//   24  u32   tri_count    sum of the MESH triangle counts (<= 262144)
//   28  u16   string_bytes size of the STRS chunk payload (0 = no STRS chunk)
//   30  u16   tag_count    <= 32 (number of tag names in the TAGS chunk)
// Then chunks back to back up to file_bytes. Each chunk: u8[4] id, u32 payload_bytes, payload, then 0-3 pad
// bytes so the next chunk starts at a multiple of 4. Unknown ids are skipped (forward compatible); each known
// id may appear at most once, except MESH which appears exactly mesh_count times (mesh i = i-th MESH chunk).
//   "STRS" string pool, string_bytes long: UTF-8 strings, each ends with a 0 byte. A "name" field is a byte offset
//          into this pool (0xFFFF = no name). Names are 1..63 bytes (without the 0).
//   "TAGS" tag_count x u16 name: tag i names bit i of an object's tags mask.
//   "ENVR" 40 bytes (optional, defaults = Env{}):
//            u32 sky_rgb, u32 ambient_rgb, u32 light_rgb   (0x00RRGGBB)
//            f32 light_dir[3]  direction the light travels (world); normalised on load; 0,0,0 = no sun
//            u32 flags         bit0 = fog on (others 0)
//            f32 fog_start, f32 fog_end   view-space distance along the camera axis; fog_start < fog_end
//   "CAMR" 40 bytes (optional, defaults = Camera{}):
//            f32 pos[3], f32 rot[4] (quaternion x,y,z,w; normalised on load), f32 fov_y (degrees, 10..160),
//            f32 near (> 0), f32 far (> near, far/near <= 100000)
//   "MESH" u16 vertex_count (1..65535), u16 tri_count (1..65535), u16 name, u16 flags (0)
//          vertex_count x f32[3] position
//          tri_count x { u16 a, u16 b, u16 c, u16 color_rgb565 }    (indices < vertex_count, CCW = front)
//          payload_bytes = 8 + 12*vertex_count + 8*tri_count
//   "OBJS" object_count x 52 bytes (required when object_count > 0):
//            u16 mesh (index, 0xFFFF = none: an invisible marker), u16 flags (ObjFlags below; other bits 0),
//            u32 tags, f32 pos[3], f32 rot[4] (x,y,z,w), f32 scale[3], u16 name, u16 reserved (0)
// Every float must be finite. The loader checks all of the above and fails cleanly (no partial scene) on any
// violation, truncation or CRC mismatch.
//
// ================================================================================================
// Memory (all allocated by Scene::load / Renderer::init, nothing per frame)
// ================================================================================================
// Scene (one block): 12 B per vertex, 8 B per triangle, sizeof(Mesh) per mesh, sizeof(Object) per object
//                    (+ extra spawn slots), + string pool + 2 B per tag.
// Renderer (one block): band depth buffer width*band_h*2 B (240x27 -> 12960 B), 8 B per projected vertex
//                    (vertex capacity), 8 B per visible-triangle slot, 14 B per vertex of the largest mesh.
// Example, the bench scene (1252 triangles / 741 vertices in objects, ~680 drawn): scene ~10.2 KB; renderer
// 34.6 KB with auto caps at band_h 27 (12960 depth + 11152 triangles + 7320 vertices + 3150 scratch), 29.8 KB
// with max_tris 800, 23.6 KB with max_tris 800 + band_h 14. A triangle or object that does not fit is skipped
// and counted in RenderStats::tris_dropped / objects_dropped (never a crash).
// Both blocks come from malloc() unless LoadOptions::alloc / RenderConfig::alloc name another allocator (the
// STUDIO game runtime places them in memory it borrows while a game runs).
//
// Per-band output (phase 6 task C): render(scene, canvas, viewport, BandTarget*) hands every finished band to the
// caller, so a band can be pushed to the display while the next one renders, a HUD can be drawn into the band
// before it goes out (no tearing between the 3D image and the HUD), or the bands can go to a small ping-pong
// buffer instead of a whole framebuffer. See BandTarget below.
#pragma once
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "jx_gfx.h"

namespace jx::g3d {

// ---------------------------------------------------------------------------------------------
// math
// ---------------------------------------------------------------------------------------------
struct Vec3 {
    float x = 0, y = 0, z = 0;
};
inline Vec3 v3(float x, float y, float z) { return Vec3{x, y, z}; }
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator-(Vec3 a) { return {-a.x, -a.y, -a.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(float s, Vec3 a) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 mul(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(Vec3 a) { return sqrtf(dot(a, a)); }
inline Vec3 normalize(Vec3 a) {
    float l = length(a);
    return l > 1e-20f ? a * (1.0f / l) : Vec3{0, 0, 0};
}
inline Vec3 lerp(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
};
Quat quat_axis_angle(Vec3 axis, float radians);
Quat quat_euler(float yaw, float pitch, float roll = 0);   // see Conventions
Quat operator*(Quat a, Quat b);                            // rotate(a*b, v) == rotate(a, rotate(b, v))
Quat normalize(Quat q);
Quat conjugate(Quat q);                                    // inverse for unit quaternions
Vec3 rotate(Quat q, Vec3 v);
Quat quat_look(Vec3 forward, Vec3 up = {0, 1, 0});        // rotation whose -Z axis points along forward
Quat slerp(Quat a, Quat b, float t);

// 3x4 affine matrix, rows: out.x = m[0][0]*x + m[0][1]*y + m[0][2]*z + m[0][3]
struct Mat34 {
    float m[3][4];
};
Mat34 mat_trs(Vec3 t, Quat r, Vec3 s);
Mat34 operator*(const Mat34 &a, const Mat34 &b);
inline Vec3 xform(const Mat34 &M, Vec3 p) {
    return {M.m[0][0] * p.x + M.m[0][1] * p.y + M.m[0][2] * p.z + M.m[0][3],
            M.m[1][0] * p.x + M.m[1][1] * p.y + M.m[1][2] * p.z + M.m[1][3],
            M.m[2][0] * p.x + M.m[2][1] * p.y + M.m[2][2] * p.z + M.m[2][3]};
}

// ---------------------------------------------------------------------------------------------
// scene data
// ---------------------------------------------------------------------------------------------
constexpr uint16_t kNone = 0xFFFF;   // "no mesh" / "no name"

struct Tri {                         // 8 bytes, same layout as in the file
    uint16_t a, b, c;                // vertex indices, CCW = front
    Color color;                     // RGB565 native
};

struct Mesh {
    const Vec3 *v = nullptr;         // positions (12 B each)
    const Tri *t = nullptr;
    uint16_t nv = 0, nt = 0;
    uint16_t name = kNone;           // string pool offset
    uint16_t flags = 0;
    Vec3 center;                     // bounding sphere (computed on load)
    float radius = 0;
};

enum ObjFlags : uint16_t {
    OBJ_HIDDEN = 1,                  // not drawn
    OBJ_UNLIT = 2,                   // face colours as-is (no light), still fogged
    OBJ_TWO_SIDED = 4,               // no backface culling (back faces lit as seen)
    OBJ_NO_FOG = 8,
    OBJ_FILE_MASK = 15,              // flags allowed in a file
    OBJ_FREE = 0x8000,               // runtime: unused spawn slot
};

struct Object {                      // 52 bytes
    Vec3 pos;
    Quat rot;
    Vec3 scale{1, 1, 1};
    uint32_t tags = 0;
    uint16_t mesh = kNone;
    uint16_t flags = 0;
    uint16_t name = kNone;
    uint16_t tint = 0;               // runtime only: RGB565 multiplied into the face colours (0 = none, 0xFFFF =
                                     // unchanged). Not stored in files: the OBJS reserved u16 stays 0.
};

// Optional allocator for the one block a Scene / Renderer owns (default: malloc / free).
struct Allocator {
    void *(*alloc)(void *ud, size_t bytes) = nullptr;   // nullptr result = out of memory
    void (*release)(void *ud, void *p) = nullptr;
    void *ud = nullptr;
};

struct Camera {
    Vec3 pos{0, 2, 6};
    Quat rot;                        // identity looks along -Z
    float fov_y = 60;                // degrees, vertical
    float near_z = 0.2f, far_z = 80; // view distance along the camera axis
};

struct Env {
    uint32_t sky = 0x8FBCE6, ambient = 0x50586A, light = 0xFFF2DC;   // 0x00RRGGBB
    Vec3 light_dir{-0.45f, -0.8f, -0.4f};                             // direction the light travels
    bool fog = true;
    float fog_start = 25, fog_end = 70;
};

struct LoadOptions {
    uint16_t extra_objects = 0;      // spare object slots for spawn()
    bool check_crc = true;           // tests may turn it off to fuzz the parser itself
    Allocator alloc;                 // where the scene block goes (kept for clear())
};

class Scene {
public:
    Scene() = default;
    ~Scene() { clear(); }
    Scene(const Scene &) = delete;
    Scene &operator=(const Scene &) = delete;

    // Load a .j3d. Returns nullptr on success, else a static error message (the scene is then empty).
    // The file is streamed straight into the scene's single allocation (no copy of the whole file).
    const char *load_file(const char *path, const LoadOptions &o = {});
    const char *load_memory(const void *data, size_t bytes, const LoadOptions &o = {});
    // From an open file, read from its current position to the end (the caller closes it). For callers whose
    // files do not come from plain fopen() (the simulator's card folder, storage::open()).
    const char *load_stream(FILE *f, const LoadOptions &o = {});
    uint32_t error_offset() const { return err_off_; }   // file offset near the error (diagnostics)
    void clear();
    bool loaded() const { return block_ != nullptr; }

    int mesh_count() const { return nmesh_; }
    const Mesh &mesh(int i) const { return meshes_[i]; }
    int object_count() const { return nobj_; }            // slots in use (indices 0..count-1, some may be FREE)
    int object_capacity() const { return obj_cap_; }
    Object &object(int i) { return objs_[i]; }
    const Object &object(int i) const { return objs_[i]; }
    const char *name(uint16_t off) const;                 // "" for kNone
    const char *object_name(int i) const { return name(objs_[i].name); }
    int find_object(const char *name) const;              // first match, -1 if none
    int tag_count() const { return ntags_; }
    const char *tag_name(int bit) const;
    uint32_t tag_mask(const char *tag) const;             // 0 if unknown
    int spawn(uint16_t mesh, Vec3 pos, Quat rot = {}, Vec3 scale = {1, 1, 1}, uint16_t flags = 0);  // -1 if full
    void despawn(int i);

    int max_mesh_verts() const { return max_nv_; }
    uint32_t total_object_tris() const;                   // sum of the triangles of all live objects with a mesh
    uint32_t total_object_verts() const;
    size_t memory_bytes() const { return block_bytes_; }

    Camera camera;
    Env env;

private:
    friend struct Loader;
    void *block_ = nullptr;
    size_t block_bytes_ = 0;
    Allocator alloc_;
    Mesh *meshes_ = nullptr;
    Object *objs_ = nullptr;
    const char *strs_ = nullptr;
    const uint16_t *tags_ = nullptr;
    int nmesh_ = 0, nobj_ = 0, obj_cap_ = 0, ntags_ = 0, max_nv_ = 0;
    uint32_t nstr_ = 0, err_off_ = 0;
};

// ---------------------------------------------------------------------------------------------
// renderer
// ---------------------------------------------------------------------------------------------
struct RenderConfig {
    int band_h = 27;                 // rows per depth band, 4..256 (240x135: 5 bands of 27; 14 -> 10 bands, half the RAM)
    int max_width = 240;             // widest viewport that will be rendered
    int max_tris = 0;                // drawn-triangle slots; 0 = auto (object total + 1/16 + 64, max 2048)
    int max_verts = 0;               // projected-vertex slots; 0 = auto (object total + 1/16 + 128, max 8192)
    uint32_t (*clock_us)() = nullptr;// optional: fills RenderStats::us_* when set
    bool debug_count = false;        // tests: no depth test, every pixel write adds 1 to the pixel (coverage)
    Allocator alloc;                 // where the renderer block goes
};

// Per-band output of render(). For each band, top to bottom, render() calls
//     uint16_t *rows = band_begin(y0, y1, &stride);
// then fills rows [y0, y1) (sky, then triangles) and calls band_end(y0, y1). `rows` points to pixel (0, y0) of a
// buffer with `stride` pixels per row, byte-swapped RGB565 like a Canvas: pixel (x, y) is rows[(y - y0) * stride + x]
// (x and y are canvas coordinates, the viewport offset included). Return nullptr to draw that band into the canvas
// as usual (it is then marked dirty there; bands that go to a target are not). band_end() is where a caller pushes
// the band to the display and/or draws overlays into it. The geometry pass runs before the first band_begin().
struct BandTarget {
    virtual uint16_t *band_begin(int y0, int y1, int *stride) = 0;
    virtual void band_end(int y0, int y1) = 0;

protected:
    ~BandTarget() = default;
};

struct RenderStats {
    uint32_t objects = 0, objects_culled = 0, objects_dropped = 0;
    uint32_t tris_in = 0, tris_backface = 0, tris_clipped = 0, tris_drawn = 0, tris_dropped = 0;
    uint32_t verts = 0, band_setups = 0, pixels = 0;
    uint32_t us_geometry = 0, us_raster = 0;
};

class Renderer {
public:
    Renderer() = default;
    ~Renderer() { release(); }
    Renderer(const Renderer &) = delete;
    Renderer &operator=(const Renderer &) = delete;

    // Allocates every buffer for this scene (call again after loading another scene). nullptr = OK.
    const char *init(const Scene &s, const RenderConfig &cfg = {});
    void release();
    size_t memory_bytes() const { return bytes_; }

    // Draws the scene (sky, then geometry) into the viewport (default: the whole canvas). Never allocates.
    void render(const Scene &s, Canvas &cv);
    void render(const Scene &s, Canvas &cv, Rect viewport, BandTarget *bands = nullptr);
    const RenderStats &stats() const { return st_; }
    int band_height() const { return cfg_.band_h; }

    // World point -> canvas pixel with the camera/viewport of the last render(). false if behind the camera.
    bool project(Vec3 world, float *sx, float *sy) const;

private:
    struct SV;
    struct TR;
    void raster_band(int y0, int y1, uint16_t *rows, int stride);
    void *block_ = nullptr;
    size_t bytes_ = 0;
    RenderConfig cfg_;
    uint16_t *zb_ = nullptr;
    SV *sv_ = nullptr;
    TR *tr_ = nullptr;
    Vec3 *scratch_ = nullptr;
    uint16_t *codes_ = nullptr;
    int sv_cap_ = 0, tr_cap_ = 0, scratch_cap_ = 0, nsv_ = 0, ntr_ = 0;
    RenderStats st_;
    // per-frame view state
    Mat34 view_{};
    float f_ = 1, cx_ = 0, cy_ = 0, near_ = 0.2f;
    float fog_dk_ = 1, fog_s_ = 0, fog_k31_ = 0;   // fog level = (dk/d - start) * k31
    Rect vp_{};
    uint16_t sky_sw_ = 0;
    Color sky_ = 0;
};

#if defined(ESP_PLATFORM)
// Device only (src/g3d_console.cpp): console command "g3d bench [n] [band_h] [max_tris]" / "g3d file <path.j3d> [n]".
void register_console();
#endif

}  // namespace jx::g3d
