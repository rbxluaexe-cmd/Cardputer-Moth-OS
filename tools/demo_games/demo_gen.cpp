// Builds the scenes of the demo games (run by tools/demo_games/build.ps1; built as a simulator-side tool, Win32).
//   demo_gen <tools/demo_games>
// Writes:
//   glowmaze/level1.j3d   the maze scene of "Glowmaze"          glowmaze/maze.luau   its layout for the script
//   builtin/demo.j3d      the bench scene for STUDIO "3D" (embedded into the firmware by build.ps1)
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include "jx_3d.h"
#include "jx_3d_build.h"

using namespace jx;
using namespace jx::g3d;

namespace {

// ---- Glowmaze ----------------------------------------------------------------------------------------------------
constexpr int kCells = 6;              // maze cells per side
constexpr int kG = kCells * 2 + 1;     // blocks per side (walls + cells + passages)
constexpr float kS = 2.0f;             // block size (m)
constexpr float kWallH = 1.6f;
constexpr float kOrg = -(kG / 2) * kS; // world x/z of block (0,0)'s centre

uint32_t g_rng = 0x6A11;
uint32_t rnd()
{
    g_rng = g_rng * 1103515245u + 12345u;
    return (g_rng >> 16) & 0x7FFF;
}

struct Maze {
    char b[kG][kG];   // b[j][i], '#' wall, ' ' open
    bool wall(int i, int j) const { return i < 0 || j < 0 || i >= kG || j >= kG || b[j][i] == '#'; }
};

void carve(Maze &m)
{
    memset(m.b, '#', sizeof m.b);
    bool seen[kCells][kCells] = {};
    std::vector<std::pair<int, int>> st{{0, 0}};
    seen[0][0] = true;
    m.b[1][1] = ' ';
    while (!st.empty()) {
        auto [cx, cz] = st.back();
        int dirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}}, nopt = 0, opt[4];
        for (int d = 0; d < 4; ++d) {
            int nx = cx + dirs[d][0], nz = cz + dirs[d][1];
            if (nx >= 0 && nz >= 0 && nx < kCells && nz < kCells && !seen[nz][nx]) opt[nopt++] = d;
        }
        if (!nopt) {
            st.pop_back();
            continue;
        }
        int d = opt[rnd() % nopt];
        int nx = cx + dirs[d][0], nz = cz + dirs[d][1];
        seen[nz][nx] = true;
        m.b[cz * 2 + 1 + dirs[d][1]][cx * 2 + 1 + dirs[d][0]] = ' ';
        m.b[nz * 2 + 1][nx * 2 + 1] = ' ';
        st.push_back({nx, nz});
    }
    // a few extra openings: loops make it a chase, not a single corridor
    for (int k = 0, made = 0; k < 200 && made < 5; ++k) {
        int i = 1 + (int)(rnd() % (kG - 2)), j = 1 + (int)(rnd() % (kG - 2));
        if (m.b[j][i] != '#') continue;
        bool horiz = (i % 2 == 0) && (j % 2 == 1), vert = (i % 2 == 1) && (j % 2 == 0);
        if (!horiz && !vert) continue;
        m.b[j][i] = ' ';
        made++;
    }
}

float bx(int i) { return kOrg + i * kS; }

// One mesh for every wall: a top per block run, and side faces only where a wall meets an open block (the outer
// faces of the border face away from the player and are never drawn, so they are left out).
int wall_mesh(SceneBuilder &b, const Maze &m)
{
    int mesh = b.add_mesh("walls");
    std::map<std::tuple<int, int, int>, int> vid;   // lattice corner (2x, level, 2z) -> vertex
    auto V = [&](float x, float y, float z) {
        auto key = std::make_tuple((int)lroundf(x * 2), (int)lroundf(y * 10), (int)lroundf(z * 2));
        auto it = vid.find(key);
        if (it != vid.end()) return it->second;
        int v = b.vert(mesh, Vec3{x, y, z});
        vid[key] = v;
        return v;
    };
    const Color top = hex(0x46B8E8), side_a = hex(0x2C4F8C), side_b = hex(0x22406F);
    const float h = kS / 2;
    for (int j = 0; j < kG; ++j) {
        for (int i = 0; i < kG;) {   // tops: runs along x
            if (!m.wall(i, j)) {
                ++i;
                continue;
            }
            int e = i;
            while (e + 1 < kG && m.wall(e + 1, j)) ++e;
            float x0 = bx(i) - h, x1 = bx(e) + h, z0 = bx(j) - h, z1 = bx(j) + h;
            b.quad(mesh, V(x0, kWallH, z1), V(x1, kWallH, z1), V(x1, kWallH, z0), V(x0, kWallH, z0), top);
            i = e + 1;
        }
        for (int i = 0; i < kG; ++i) {
            if (!m.wall(i, j)) continue;
            float x0 = bx(i) - h, x1 = bx(i) + h, z0 = bx(j) - h, z1 = bx(j) + h;
            if (i + 1 < kG && !m.wall(i + 1, j))   // +X face
                b.quad(mesh, V(x1, 0, z1), V(x1, 0, z0), V(x1, kWallH, z0), V(x1, kWallH, z1), side_a);
            if (i - 1 >= 0 && !m.wall(i - 1, j))   // -X face
                b.quad(mesh, V(x0, 0, z0), V(x0, 0, z1), V(x0, kWallH, z1), V(x0, kWallH, z0), side_a);
            if (j + 1 < kG && !m.wall(i, j + 1))   // +Z face
                b.quad(mesh, V(x0, 0, z1), V(x1, 0, z1), V(x1, kWallH, z1), V(x0, kWallH, z1), side_b);
            if (j - 1 >= 0 && !m.wall(i, j - 1))   // -Z face
                b.quad(mesh, V(x1, 0, z0), V(x0, 0, z0), V(x0, kWallH, z0), V(x1, kWallH, z0), side_b);
        }
    }
    return mesh;
}

int floor_mesh(SceneBuilder &b)
{
    int mesh = b.add_mesh("floor");
    const int n = 4;
    const float size = kG * kS, cell = size / n, o = -size / 2;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            float x0 = o + i * cell, x1 = x0 + cell, z0 = o + j * cell, z1 = z0 + cell;
            int a = b.vert(mesh, Vec3{x0, 0, z1}), c = b.vert(mesh, Vec3{x1, 0, z1}), d = b.vert(mesh, Vec3{x1, 0, z0}),
                e = b.vert(mesh, Vec3{x0, 0, z0});
            b.quad(mesh, a, c, d, e, ((i + j) & 1) ? hex(0x1A2036) : hex(0x222B48));
        }
    return mesh;
}

int gem_mesh(SceneBuilder &b)
{
    int m = b.add_mesh("gem");
    const float r = 0.3f, hh = 0.42f;
    int top = b.vert(m, Vec3{0, hh, 0}), bot = b.vert(m, Vec3{0, -hh, 0});
    int ring[4] = {b.vert(m, Vec3{r, 0, 0}), b.vert(m, Vec3{0, 0, -r}), b.vert(m, Vec3{-r, 0, 0}), b.vert(m, Vec3{0, 0, r})};
    for (int k = 0; k < 4; ++k) {
        int a = ring[k], c = ring[(k + 1) % 4];
        b.tri(m, top, a, c, (k & 1) ? hex(0x7CF7C9) : hex(0x3DD9A0));
        b.tri(m, bot, c, a, (k & 1) ? hex(0x2BB585) : hex(0x5BE8B8));
    }
    return m;
}

int ball_mesh(SceneBuilder &b)
{
    int m = b.ico("ball", 0.4f, 1, hex(0xFFD166));
    auto &mb = b.meshes[(size_t)m];
    for (auto &t : mb.t) {   // two-tone bands so rolling shows
        Vec3 c = (mb.v[t.a] + mb.v[t.b] + mb.v[t.c]) * (1.0f / 3);
        if (fabsf(c.x) < 0.14f || fabsf(c.y) < 0.14f) t.color = hex(0xFF7A3D);
    }
    return m;
}

bool build_glowmaze(const std::string &dir)
{
    Maze m;
    carve(m);
    SceneBuilder b;
    b.env.sky = 0x121633;
    b.env.ambient = 0x464E78;
    b.env.light = 0xEDE6FF;
    b.env.light_dir = Vec3{-0.45f, -0.8f, -0.3f};
    b.env.fog = true;
    b.env.fog_start = 9;
    b.env.fog_end = 24;
    b.camera.fov_y = 64;
    b.camera.near_z = 0.2f;
    b.camera.far_z = 26;

    int walls = wall_mesh(b, m), floor = floor_mesh(b);
    gem_mesh(b);   // spawned by the script
    int ball = ball_mesh(b);
    int pad = b.cylinder("pad", 0.85f, 0.08f, 8, hex(0xF2F2F2), hex(0xFFFFFF));
    int beacon = b.pyramid("beacon", 0.5f, 0.9f, hex(0xFFFFFF));
    b.object("floor", floor, Vec3{0, 0, 0});
    b.object("walls", walls, Vec3{0, 0, 0});

    // start: cell (0,0); exit: the far corner cell; gems: dead ends far from the start
    const int si = 1, sj = 1, ei = kG - 2, ej = kG - 2;
    b.object("ball", ball, Vec3{bx(si), 0.4f, bx(sj)});
    b.object("portal", pad, Vec3{bx(ei), 0.0f, bx(ej)});
    b.object("beacon", beacon, Vec3{bx(ei), 0.5f, bx(ej)}, Quat{}, Vec3{1, 1, 1}, OBJ_UNLIT);

    // BFS distances from the start for gem placement
    int dist[kG][kG];
    for (auto &r : dist)
        for (int &d : r) d = -1;
    std::vector<std::pair<int, int>> q{{si, sj}};
    dist[sj][si] = 0;
    for (size_t k = 0; k < q.size(); ++k) {
        auto [i, j] = q[k];
        const int dd[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (auto &d : dd) {
            int ni = i + d[0], nj = j + d[1];
            if (!m.wall(ni, nj) && dist[nj][ni] < 0) {
                dist[nj][ni] = dist[j][i] + 1;
                q.push_back({ni, nj});
            }
        }
    }
    struct Spot {
        int i, j, score;
    };
    std::vector<Spot> spots;
    for (int j = 1; j < kG; j += 2)
        for (int i = 1; i < kG; i += 2) {
            if ((i == si && j == sj) || (i == ei && j == ej) || dist[j][i] < 0) continue;
            int open = !m.wall(i + 1, j) + !m.wall(i - 1, j) + !m.wall(i, j + 1) + !m.wall(i, j - 1);
            spots.push_back({i, j, dist[j][i] + (open == 1 ? 40 : 0)});
        }
    std::sort(spots.begin(), spots.end(), [](const Spot &a, const Spot &c) { return a.score > c.score; });
    std::vector<Spot> gems;
    for (const Spot &s : spots) {   // spread out: not next to another gem
        bool near = false;
        for (const Spot &g : gems) near |= abs(g.i - s.i) + abs(g.j - s.j) <= 2;
        if (!near) gems.push_back(s);
        if (gems.size() == 8) break;
    }

    if (const char *e = b.validate()) {
        fprintf(stderr, "glowmaze: %s\n", e);
        return false;
    }
    if (!b.save((dir + "/glowmaze/level1.j3d").c_str())) return false;

    FILE *f = fopen((dir + "/glowmaze/maze.luau").c_str(), "wb");
    if (!f) return false;
    fprintf(f, "-- GENERATED by tools/demo_games/demo_gen.cpp (build.ps1) - do not edit.\n");
    fprintf(f, "-- The maze of level1.j3d: rows[j] is block row j (z), character i+1 is block i (x); '#' = wall.\n");
    fprintf(f, "return {\n  size = %g,\n  n = %d,\n  origin = %g,\n  wall_h = %g,\n", kS, kG, kOrg, kWallH);
    // heading (camera convention: 0 looks along -Z, 90 along -X): face the first open way out of the start cell
    int heading = !m.wall(si + 1, sj) ? 270 : !m.wall(si, sj + 1) ? 180 : !m.wall(si - 1, sj) ? 90 : 0;
    fprintf(f, "  start = { %g, %g },\n  exit = { %g, %g },\n  start_heading = %d,\n", bx(si), bx(sj), bx(ei), bx(ej),
            heading);
    fprintf(f, "  gems = {\n");
    for (const Spot &g : gems) fprintf(f, "    { %g, %g },\n", bx(g.i), bx(g.j));
    fprintf(f, "  },\n  rows = {\n");
    for (int j = 0; j < kG; ++j) fprintf(f, "    \"%.*s\",\n", kG, m.b[j]);
    fprintf(f, "  },\n}\n");
    fclose(f);

    size_t tris = 0, verts = 0;
    for (auto &mm : b.meshes) tris += mm.t.size(), verts += mm.v.size();
    printf("glowmaze: %d blocks, %zu gems, %zu meshes, %zu objects, %zu tris, %zu verts\n", kG, gems.size(),
           b.meshes.size(), b.objects.size(), tris, verts);
    for (int j = 0; j < kG; ++j) printf("  %.*s\n", kG, m.b[j]);
    return true;
}

bool build_builtin(const std::string &dir)
{
    SceneBuilder b;
    build_bench_scene(b);
    if (!b.save((dir + "/builtin/demo.j3d").c_str())) return false;
    size_t tris = 0;
    for (auto &o : b.objects)
        if (o.mesh >= 0) tris += b.meshes[(size_t)o.mesh].t.size();
    printf("builtin: bench scene, %zu objects, %zu object tris\n", b.objects.size(), tris);
    return true;
}

}  // namespace

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: demo_gen <tools/demo_games>\n");
        return 2;
    }
    std::string dir = argv[1];
    bool ok = build_glowmaze(dir) && build_builtin(dir);
    return ok ? 0 : 1;
}
